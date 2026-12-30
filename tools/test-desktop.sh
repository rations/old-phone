#!/usr/bin/env bash
# Starts Devuan with its desktop in QEMU, on a made-up screen like the one the G51's bootloader leaves behind,
# and saves a picture of it as out/desktop.png. It touches no phone. It uses the G51 kernel, but QEMU's hardware.
#   SPLASH='8 12 16' tools/test-desktop.sh    starts with the splash, and saves pictures of those seconds as out/splash-8.png ...
set -euo pipefail
export PATH=$PATH:/usr/sbin:/sbin
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
out=$root/out
qemu=${QEMU:-$(command -v qemu-system-aarch64 || echo "$out/host/qemu/usr/bin/qemu-system-aarch64")}
work=$(mktemp -d "$out/test-desktop.XXXXXX")
trap 'rm -rf "$work"' EXIT
cp --sparse=always --reflink=auto "$out/rootfs.ext4" "$work/disk"
# The files of rootfs/overlay as they are now, so that a change can be seen without building the system again.
{ cd "$root/rootfs/overlay"; find . -mindepth 1 -type d -printf 'mkdir %P\n'; find . -type f -printf 'rm %P\nwrite %p %P\n'; } >"$work/files"
# With --keyboard, the on-screen keyboard is shown.
if [[ ${1:-} == --keyboard ]]; then
    sed 's#<StartupCommand>/usr/lib/old-phone/keyboard start#<StartupCommand>sleep 14; /usr/lib/old-phone/keyboard toggle</StartupCommand>\n&#' etc/old-phone/jwmrc >"$work/jwmrc"
    printf 'rm etc/old-phone/jwmrc\nwrite %s etc/old-phone/jwmrc\n' "$work/jwmrc" >>"$work/files"
fi
mkdir "$work/s"
debugfs -R "rdump /usr/share/glib-2.0/schemas $work/s" "$work/disk" >/dev/null 2>&1
cp usr/share/glib-2.0/schemas/* "$work/s/schemas/"
glib-compile-schemas "$work/s/schemas"
printf 'rm %s\nwrite %s %s\n' usr/share/glib-2.0/schemas/gschemas.compiled "$work/s/schemas/gschemas.compiled" \
    usr/share/glib-2.0/schemas/gschemas.compiled >>"$work/files"
debugfs -w -f "$work/files" "$work/disk" >/dev/null 2>&1
cd "$root"
machine=(-M virt -cpu cortex-a76 -smp 6 -m 3072 -display none -nic none -no-reboot
    -drive "file=$work/disk,format=raw,if=none,id=d,cache=unsafe" -device virtio-blk-device,drive=d)
"$qemu" "${machine[@]}" -M dumpdtb="$work/v.dtb" 2>/dev/null
{ dtc -q -I dtb -O dts "$work/v.dtb"; cat <<'D'
/ {
	chosen { #address-cells = <2>; #size-cells = <2>; ranges;
		framebuffer@85200000 { compatible = "simple-framebuffer"; reg = <0 0x85200000 0 0xc00000>;
			width = <1080>; height = <2460>; stride = <4320>; format = "a8r8g8b8"; }; };
	reserved-memory { #address-cells = <2>; #size-cells = <2>; ranges;
		splash@85200000 { reg = <0 0x85200000 0 0xc00000>; no-map; }; };
};
D
} | dtc -q -I dts -O dtb -o "$work/s.dtb"
screen='console=tty0'
[[ -z ${SPLASH:-} ]] || screen='console=ttynull logo.nologo vt.global_cursor_default=0 splash'
{ now=0
  for t in ${SPLASH:-}; do sleep $((t - now)); now=$t; echo "pmemsave 0x85200000 0xc00000 \"$work/fb-$t\""; done
  sleep $((${WAIT:-40} - now)); echo "pmemsave 0x85200000 0xc00000 \"$work/fb\""; sleep 1; echo quit; } |
    "$qemu" "${machine[@]}" -dtb "$work/s.dtb" -kernel "$out/build-g51/arch/arm64/boot/Image" -monitor stdio \
        -append "$screen console=ttyAMA0 loglevel=7 rdinit=/init oldphone.root=virtio0" -serial "file:$work/console" >/dev/null
for t in "" ${SPLASH:-}; do
python3 -I - "$work/fb${t:+-$t}" "$out/$([[ -n $t ]] && echo "splash-$t" || echo desktop).png" <<'PY'
import struct, sys, zlib
f = open(sys.argv[1], "rb").read()
w, h = 1080, 2460
raw = bytearray()
for y in range(0, h, 2):    # half size
    row = f[y * w * 4:(y + 1) * w * 4]
    line = bytearray(w // 2 * 3)
    line[0::3], line[1::3], line[2::3] = row[2::8], row[1::8], row[0::8]
    raw += b"\0" + line
chunk = lambda n, c: struct.pack(">I", len(c)) + n + c + struct.pack(">I", zlib.crc32(n + c))
open(sys.argv[2], "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w // 2, h // 2, 8, 2, 0, 0, 0))
                              + chunk(b"IDAT", zlib.compress(bytes(raw))) + chunk(b"IEND", b""))
PY
done
cp "$work/console" "$out/desktop-console.log"
fsck.ext4 -fy "$work/disk" >/dev/null 2>&1 || true
show() { debugfs -R "cat $1" "$work/disk" 2>/dev/null; }
if show /var/log/Xorg.0.log | grep -q . ; then log=/var/log/Xorg.0.log; else log=/home/phone/.local/state/xorg/Xorg.0.log; fi
show "$log" >"$out/desktop-x.log"; show /home/phone/.desktop.log >"$out/desktop-session.log"
grep -aE 'simpledrm|Kernel panic|Internal error' "$work/console" || true
grep -E '\(EE\)|modeset.*(Output|using)|Modeline "?1080' "$out/desktop-x.log" | head -20 || true
echo '--- session messages'; tail -n 15 "$out/desktop-session.log"
echo "Picture: out/desktop.png"
