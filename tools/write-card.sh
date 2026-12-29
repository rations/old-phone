#!/usr/bin/env bash
# Erases a microSD card in this computer's card reader and writes the Devuan system to it. It touches no phone.
#   sudo tools/write-card.sh /dev/sdX [IMAGE]      IMAGE: default out/rootfs.ext4
# It refuses anything but an unused USB disk of 8 to 600 GB, shows what is on it, and asks before it erases.
set -euo pipefail
export LC_ALL=C PATH=/usr/sbin:/usr/bin:/sbin:/bin
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
stop() { echo "Stopped, nothing was written: $*" >&2; exit 1; }
[[ $# -ge 1 && $# -le 2 ]] || { sed -n '3,4s/^# //p' "$0" >&2; exit 2; }
disk=$(readlink -f "$1") image=${2:-$root/out/rootfs.ext4}
[[ $EUID -eq 0 ]] || stop 'run it with sudo.'
[[ -s $image ]] || stop "no image at $image."
[[ $(blkid -p -s LABEL -o value "$image") == oldphone ]] || stop 'the image is not the Devuan system.'
[[ -b $disk ]] || stop "$disk is not a disk."
get() { lsblk -dbno "$1" "$disk" | xargs; }
[[ $(get TYPE) == disk ]] || stop "$disk is not a whole disk."
[[ $(get TRAN) == usb && $(get RM) == 1 ]] || stop "$disk is not a removable USB disk."
bytes=$(get SIZE)
((bytes >= 8000000000 && bytes <= 600000000000)) || stop "$disk has an unexpected size, $bytes bytes."
[[ $(get RO) == 0 ]] || stop 'the card is write-protected.'
in_use() { lsblk -nro MOUNTPOINTS "$disk" | grep -q . || [[ -n $(find /sys/class/block/"${disk##*/}"*/holders/ -mindepth 1 2>/dev/null) ]]; }
! in_use || stop "$disk is in use. Close its window or unmount it first."

lsblk -o NAME,SIZE,FSTYPE,LABEL,MODEL "$disk"
read -r -p "Everything on $disk will be lost. Type ERASE to go on: " answer
[[ $answer == ERASE ]] || stop 'not confirmed.'
[[ $(get SIZE) == "$bytes" ]] && ! in_use || stop 'the card changed or was opened in the meantime.'

echo 'label: gpt
start=4MiB, type=L, name=oldphone' | sfdisk --quiet --wipe always --wipe-partitions always "$disk"
udevadm settle
part=$(lsblk -nrpo NAME,TYPE "$disk" | awk '$2 == "part" {print $1}')
[[ $(wc -w <<<"$part") == 1 && -b $part ]] || { echo 'The new partition did not appear.' >&2; exit 1; }
echo 'Writing...'
dd if="$image" of="$part" bs=4M oflag=direct conv=fsync status=progress
echo 'Reading it back...'
# Straight from the card, not from this computer's memory.
want=$(sha256sum <"$image")
got=$(dd if="$part" bs=4M iflag=direct,count_bytes count="$(stat -c %s "$image")" status=progress | sha256sum)
[[ $got == "$want" ]] || { echo 'FAIL: the card does not hold what was written. Try another card.' >&2; exit 1; }
sync
echo "DONE: the card is ready and can be taken out."
