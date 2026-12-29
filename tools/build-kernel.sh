#!/usr/bin/env bash
# Builds Linux 7.3.7 with the unmodified Moto G62 (rhodec) patch, in out/. It touches no phone.
# This image is for the G62 board. It is a compile check and must not be booted on the G51.
set -euo pipefail

version=7.3.7
sha256=c4cbb90c12f90d59e49320b9ab0b5e7b7de0c15dd56ede5bc0c81ba16b30e59d
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
third_party=${THIRD_PARTY:-$HOME/third_party}
tarball=$third_party/linux-$version-dl/linux-$version.tar.xz
g62=$third_party/motog62-kernel
src=$root/out/linux-$version
build=$root/out/build-g62
jobs=${JOBS:-$(nproc)}

export ARCH=arm64 CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}
# Keep this computer's user and host names out of the kernel image.
export KBUILD_BUILD_USER=old-phone KBUILD_BUILD_HOST=old-phone

if [[ ! -e $src/.patched ]]; then
    echo "$sha256  $tarball" | sha256sum -c -
    rm -rf "$src"
    mkdir -p "$root/out"
    tar -xf "$tarball" -C "$root/out"
    # The diff lists six files a second time through the symlinks in scripts/dtc/include-prefixes.
    # Left in, they fail as already applied.
    filterdiff -p1 -x 'scripts/dtc/include-prefixes/*' "$g62/linux-$version-rhodec-full.diff" >"$root/out/g62.diff"
    patch -d "$src" -p1 --batch --forward --fuzz=0 <"$root/out/g62.diff"
    touch "$src/.patched"
fi

mkdir -p "$build"
cp "$g62/kernel.config" "$build/.config"
# The published config names an initramfs on its author's computer, and appends a Git version.
"$src/scripts/config" --file "$build/.config" \
    --set-str INITRAMFS_SOURCE '' --disable LOCALVERSION_AUTO --set-str LOCALVERSION '-g62'
make -C "$src" O="$build" olddefconfig
make -C "$src" O="$build" -j"$jobs" Image modules qcom/sm4350-motorola-rhodec.dtb
ls -l "$build/arch/arm64/boot/Image" "$build/arch/arm64/boot/dts/qcom/sm4350-motorola-rhodec.dtb"
