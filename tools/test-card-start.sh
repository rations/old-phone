#!/usr/bin/env bash
# Starts Devuan from a made-up microSD card in QEMU, with the G51 kernel and the ramdisk inside it. It touches no phone.
# A second machine gets a card without our system and must end up in the rescue system.
# It does not test the phone's card slot. Needs out/build-g51 and out/rootfs.ext4.
set -euo pipefail
export PATH=$PATH:/usr/sbin:/sbin
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
out=$root/out
qemu=${QEMU:-$(command -v qemu-system-aarch64 || echo "$out/host/qemu/usr/bin/qemu-system-aarch64")}
work=$(mktemp -d "$out/test-card.XXXXXX")
pids=()
trap 'kill "${pids[@]}" 2>/dev/null || true; rm -rf "$work"' EXIT
fail() { echo "FAIL: $*" >&2; tail -n 40 "$work/good.console" >&2; exit 1; }
# The same layout as tools/write-card.sh, 1 GB larger than the image, so that growing is tested.
truncate -s "$(($(stat -c %s "$out/rootfs.ext4") + 1024 * 1048576))" "$work/good"
truncate -s 64M "$work/other"
for d in good other; do
    echo 'label: gpt
start=4MiB, type=L, name=oldphone' | sfdisk --quiet "$work/$d"
done
dd if="$out/rootfs.ext4" of="$work/good" bs=4M seek=1 conv=notrunc,sparse status=none
for d in good other; do
    "$qemu" -M virt -cpu cortex-a76 -smp 2 -m 1536 -display none -nic none -no-reboot \
        -kernel "$out/build-g51/arch/arm64/boot/Image" \
        -append 'console=ttyAMA0 loglevel=7 printk.devkmsg=on panic=5 rdinit=/init androidboot.device=cypfq oldphone.root=virtio0' \
        -drive "file=$work/$d,format=raw,if=none,id=d,cache=unsafe" -device virtio-blk-device,drive=d \
        -serial "file:$work/$d.console" >"$work/$d.qemu" 2>&1 &
    pids+=($!)
done
seen() { grep -qE "$2" "$work/$1.console" 2>/dev/null; }
for ((i = 0; i < 90; i++)); do
    seen good 'OpenBSD Secure Shell server|Kernel panic' && seen other 'rescue: no USB controller|Kernel panic' && break
    sleep 1
done
sleep 5
seen good 'rescue: starting Devuan from vda1' || fail 'the card was not chosen'
seen good 'INIT: version' || fail 'Devuan did not start'
! seen good 'Kernel panic|Internal error|EXT4-fs error' || fail 'kernel trouble'
seen other 'no usable card with Devuan' && ! seen other 'Kernel panic' || fail 'no way back to the rescue system'
[[ -z ${KEEP:-} ]] || cp "$work"/*.console "$KEEP/"
kill "${pids[@]}"; wait 2>/dev/null || true
dd if="$work/good" of="$work/fs" bs=4M skip=1 conv=sparse status=none
e2fsck -fy "$work/fs" >/dev/null 2>&1 || true    # it was switched off while running
debugfs -R 'stat /var/lib/old-phone/firstboot-done' "$work/fs" 2>&1 | grep -q 'Type: regular' || fail 'the first start did not finish'
blocks=$(dumpe2fs -h "$work/fs" 2>/dev/null | awk '/^Block count/ {print $3}')
((blocks * 4096 > $(stat -c %s "$out/rootfs.ext4") + 900 * 1048576)) || fail 'the filesystem did not grow'
echo "PASS: Devuan started from the card, finished its first start and filled the card (${i}s)."
echo 'PASS: with another card the rescue system started.'
