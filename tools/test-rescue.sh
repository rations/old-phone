#!/usr/bin/env bash
# Tests the rescue ramdisk and backup.py in QEMU with a made-up phone disk. It touches no phone.
# The virtual machine plugs its USB gadget into its own USB host (dummy_hcd), so the serial ports are real
# USB serial ports. It does not test the phone's kernel, USB chip or bootloader.
# Needs out/build-qemu (a generic arm64 kernel; see docs/RESCUE.md) and out/rescue.cpio.gz.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
out=$root/out
qemu=${QEMU:-$(command -v qemu-system-aarch64 || echo "$out/host/qemu/usr/bin/qemu-system-aarch64")}
image=$out/build-qemu/arch/arm64/boot/Image
work=$(mktemp -d "$out/test-rescue.XXXXXX")
pid=''
trap '[[ -z $pid ]] || kill "$pid" 2>/dev/null || true; rm -rf "$work"' EXIT
fail() { echo "FAIL: $*" >&2; tail -n 40 "$work/console" >&2; exit 1; }

labels=(modemst1 modemst2 fsg_a fsg_b fsc persist boot_a boot_b vendor_boot_a dtbo_a vbmeta_a super)
truncate -s 80M "$work/disk"
n=0
for l in "${labels[@]}"; do
    n=$((n + 1)); size=3M; [[ $l == super ]] && size=20M; [[ $l == fsc ]] && size=128K
    /usr/sbin/sgdisk -n "$n:0:+$size" -c "$n:$l" "$work/disk" >/dev/null
done
# Random contents, so that every byte value crosses the serial port.
part() { /usr/sbin/sgdisk -i "$1" "$work/disk" | awk -v k="$2" '$0 ~ k {print $3}'; }
for ((i = 1; i <= n; i++)); do
    s=$(part "$i" 'First sector'); e=$(part "$i" 'Last sector')
    dd if=/dev/urandom of="$work/disk" bs=512 seek="$s" count=$((e - s + 1)) conv=notrunc status=none
    dd if="$work/disk" of="$work/want.${labels[i - 1]}" bs=512 skip="$s" count=$((e - s + 1)) status=none
done
before=$(sha256sum <"$work/disk")

mkdir "$work/t"
cat >"$work/t/test-init" <<'T'
#!/rescue/busybox sh
# Runs beside the real /init: plays the part of the computer at the other end of the USB cable.
B=/rescue/busybox
# A background shell needs /dev/null, and /init has not made it yet.
$B mkdir -p /dev; $B mknod /dev/null c 1 3
(
    while [ ! -c /dev/ttyACM1 ] || [ ! -c /dev/vport1p1 ]; do $B sleep 1; done
    # Kept open: serial ports go back to echoing when the last program closes them.
    exec 3<>/dev/vport1p1 4<>/dev/ttyACM1 5<>/dev/ttyACM0
    $B stty raw -echo <&4; $B stty raw -echo <&5
    # Through the kernel log: writing to the emulated console beside the kernel stalled at times.
    while read -r line; do echo "SHELL: $line" >/dev/kmsg; done </dev/ttyACM0 &
    echo >/dev/ttyACM0; $B sleep 1
    echo 'id; dd if=/dev/zero of=/dev/vda1 bs=512 count=1; echo WRITE-EXIT=$?; for i in vda vda1 vda12; do echo RO-$i=$(blockdev --getro /dev/$i); done; echo DONE-$((40 + 2))' >/dev/ttyACM0
    $B cat <&4 >&3 &
    # This port reads as finished until the computer opens it.
    while :; do $B cat <&3 >&4; $B sleep 1; done
) &
exec /init
T
chmod 755 "$work/t/test-init"
(cd "$work/t" && echo test-init | cpio --quiet -o -H newc --owner=0:0) | gzip -n >"$work/t.gz"
cat "$out/rescue.cpio.gz" "$work/t.gz" >"$work/ramdisk"

"$qemu" -M virt -cpu cortex-a72 -smp 2 -m 1024 -display none -no-reboot -nic none \
    -kernel "$image" -initrd "$work/ramdisk" \
    -append 'console=ttyAMA0 loglevel=7 printk.devkmsg=on rdinit=/test-init androidboot.device=cypfq' \
    -drive "file=$work/disk,format=raw,if=none,id=d" -device virtio-blk-pci,drive=d \
    -device virtio-serial-pci -chardev pty,id=h -device virtserialport,chardev=h \
    -serial "file:$work/console" >"$work/qemu" 2>&1 &
pid=$!
for ((i = 0; i < 30; i++)); do
    grep -q 'DONE-42' "$work/console" 2>/dev/null && break
    kill -0 "$pid" 2>/dev/null || { cat "$work/qemu" >&2; fail 'QEMU stopped'; }
    sleep 1
done
grep -q 'DONE-42' "$work/console" || fail 'the rescue shell did not answer in 30 seconds'
pty=$(grep -oE '/dev/pts/[0-9]+' "$work/qemu")
sleep 1
grep -E 'SHELL:|rescue:' "$work/console" | tr -d '\r' | grep -v 'SHELL: $'
grep -q 'SHELL: .*uid=0' "$work/console" || fail 'no root shell'
grep -qE 'SHELL: WRITE-EXIT=[1-9]' "$work/console" || fail 'a write to a partition was not refused'
[[ $(grep -cE 'SHELL: RO-vda[0-9]*=1' "$work/console") -eq 3 ]] || fail 'a disk is not read-only'

echo '--- wrong phone must be refused'
"$root/tools/backup.py" --port "$pty" --device other --out "$work/b" && fail 'accepted the wrong phone'
[[ ! -e $work/b ]] || fail 'wrote files for the wrong phone'
echo '--- backup'
"$root/tools/backup.py" --port "$pty" --max-mib 10 --out "$work/b" || fail 'backup.py failed'
for l in "${labels[@]}"; do
    [[ $l == super ]] && { [[ ! -e $(echo "$work"/b/*/vda.super.img) ]] || fail 'super was not skipped'; continue; }
    cmp "$work/want.$l" "$work"/b/*/"vda.$l.img" || fail "$l differs"
done
(cd "$work"/b/* && sha256sum -c --quiet SHA256SUMS)
cmp <(head -c 131072 "$work/disk"; tail -c 131072 "$work/disk") "$work"/b/*/vda.partition-tables.bin
kill "$pid"; wait "$pid" 2>/dev/null || true; pid=''
[[ $(sha256sum <"$work/disk") == "$before" ]] || fail 'the disk changed'
echo 'PASS: root shell, disks read-only, backup matches, disk unchanged'
