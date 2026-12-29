#!/usr/bin/env bash
# Packs the RAM-only rescue system. It touches no phone.
#   tools/make-rescue.sh --ramdisk        build only out/rescue.cpio.gz
#   tools/make-rescue.sh STOCK_BOOT_IMG   also build out/rescue-boot.img with the kernel of that image
# STOCK_BOOT_IMG is boot.img from the stock firmware that matches the phone's build exactly.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
out=$root/out
[[ $# -eq 1 ]] || { sed -n '2,5s/^# //p' "$0" >&2; exit 2; }

if [[ ! -s $out/host/busybox-arm64 ]]; then
    echo 'Fetching the arm64 busybox-static package from Devuan (signature checked by apt).'
    mkdir -p "$out/host"
    "$root/tools/in-arm64.sh" mmdebstrap --mode=root --architectures=arm64 --variant=extract \
        --include=busybox-static --keyring=/usr/share/keyrings/devuan-archive-keyring.gpg --format=tar \
        excalibur "$out/host/busybox.tar" "${MIRROR:-http://au.deb.devuan.org/merged}"
    tar -xOf "$out/host/busybox.tar" ./usr/bin/busybox >"$out/host/busybox-arm64"
    chmod 755 "$out/host/busybox-arm64"
fi

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
mkdir -p "$stage/r/rescue"
install -m 755 "$out/host/busybox-arm64" "$stage/r/rescue/busybox"
install -m 755 "$root/tools/rescue/serve" "$stage/r/rescue/serve"
install -m 755 "$root/tools/rescue/init" "$stage/r/init"
# gzip: the stock kernel has bzip2, lzma, xz and lzo turned off.
(cd "$stage/r" && find . -mindepth 1 | LC_ALL=C sort | cpio --quiet -o -H newc --owner=0:0 --reproducible) |
    gzip -9n >"$out/rescue.cpio.gz"
ls -l "$out/rescue.cpio.gz"
[[ $1 == --ramdisk ]] && exit 0

unpack_bootimg --boot_img "$1" --out "$stage/boot" >"$stage/info"
field() { sed -n "s/^$1: *//p" "$stage/info"; }
version=$(field 'boot image header version')
if [[ $version != 3 ]]; then
    echo "This image has header version ${version:-unknown}. Version 3 was expected, so nothing was built." >&2
    exit 1
fi
mkbootimg --header_version 3 --kernel "$stage/boot/kernel" --ramdisk "$out/rescue.cpio.gz" \
    --os_version "$(field 'os version')" --os_patch_level "$(field 'os patch level')" \
    --cmdline "$(field 'command line args')" --output "$out/rescue-boot.img"
sed 's/^/  /' "$stage/info"
ls -l "$out/rescue-boot.img"
