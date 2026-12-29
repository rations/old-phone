#!/usr/bin/env bash
# Starts the G51 kernel in QEMU through our boot stub, with QEMU's device tree in place of the phone's. It touches no phone.
# It tests the stub, the packing and that the kernel reaches our /init. It does not test the G51's hardware or device tree.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
out=$root/out
qemu=${QEMU:-$(command -v qemu-system-aarch64 || echo "$out/host/qemu/usr/bin/qemu-system-aarch64")}
work=$(mktemp -d "$out/test-g51.XXXXXX")
pid=''
trap '[[ -z $pid ]] || kill "$pid" 2>/dev/null || true; rm -rf "$work"' EXIT
machine=(-M virt -cpu cortex-a76 -smp 2 -m 1024 -display none -nic none -no-reboot)
"$qemu" "${machine[@]}" -M dumpdtb="$work/virt.dtb" 2>/dev/null
"$root/kernel/boot/pack.py" "$out/build-g51/arch/arm64/boot/Image" "$work/virt.dtb" "$work/t.img" \
    --cmdline 'console=ttyAMA0 loglevel=7 rdinit=/init stubtest=ok' >/dev/null
"$qemu" "${machine[@]}" -kernel "$work/t.img.kernel" -serial "file:$work/console" &
pid=$!
for ((i = 0; i < 40; i++)); do
    grep -q 'rescue: disks and partitions' "$work/console" 2>/dev/null && break
    sleep 1
done
# The command line shows that the kernel used the device tree from inside the image.
for want in 'Linux version 7.3.7-g51' 'Kernel command line: .*stubtest=ok' 'Run /init as init process' 'rescue: disks and partitions'; do
    grep -q "$want" "$work/console" || { echo "FAIL: no '$want'"; tail -n 30 "$work/console"; exit 1; }
done
! grep -E 'Kernel panic|Internal error|Oops' "$work/console" || { echo FAIL; exit 1; }
# The marks, with a kernel that only loops, so that nothing overwrites them. 3 GB of memory covers the G51's addresses.
kill "$pid"; wait "$pid" 2>/dev/null || true
pid=''
python3 - "$work/loop" <<'PY'
import struct, sys
open(sys.argv[1], "wb").write(struct.pack("<II6Q", 0x14000000, 0, 0, 4096, 10, 0, 0, 0) + b"ARM\x64" + bytes(4036))
PY
"$root/kernel/boot/pack.py" "$work/loop" "$work/virt.dtb" "$work/m.img" --marks --cmdline x >/dev/null
{ sleep 4; echo "pmemsave 0x85200000 0xc00000 \"$work/fb\""; echo "pmemsave 0xaf03f800 128 \"$work/log\""; echo quit; } |
    timeout 40 "$qemu" "${machine[@]}" -m 3072 -kernel "$work/m.img.kernel" -monitor stdio >/dev/null
python3 - "$work/fb" "$work/log" <<'PY'
import struct, sys
fb, log = (open(f, "rb").read() for f in sys.argv[1:])
a, b = 1800 * 4320, 2000 * 4320
sig, start, size = struct.unpack_from("<4sII", log)
ok = fb[a:b] == b"\xff" * (b - a) and not any(fb[:a]) and not any(fb[b:])
ok = ok and sig == b"DBGC" and start == size and log[12:12 + size].startswith(b"old-phone stub ran") and log[11 + size] == 10
sys.exit(0 if ok else "FAIL: the stub's marks are wrong")
PY
echo "PASS: the stub draws its bar and marks the crash log area."
echo "PASS: the stub started the kernel, which used the built-in device tree and ran our /init (${i}s)."
