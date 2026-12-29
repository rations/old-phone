#!/usr/bin/env bash
# Builds a generic arm64 kernel in out/build-qemu for tools/test-rescue.sh and tools/test-rootfs.sh.
# It uses the source that tools/build-kernel.sh unpacked. It is not for any phone.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
src=$root/out/linux-7.3.7 build=$root/out/build-qemu
[[ -e $src/.patched ]] || { echo 'Run tools/build-kernel.sh first.' >&2; exit 1; }
export ARCH=arm64 CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-} KBUILD_BUILD_USER=old-phone KBUILD_BUILD_HOST=old-phone
mkdir -p "$build"
make -s -C "$src" O="$build" defconfig
# dummy_hcd is a USB device controller wired to a USB host in the same machine.
"$src/scripts/config" --file "$build/.config" -d MODULES -d DEBUG_INFO -e DEBUG_INFO_NONE \
    -e USB_GADGET -e USB_DUMMY_HCD -e CONFIGFS_FS -e USB_CONFIGFS -e USB_CONFIGFS_ACM -e USB_CONFIGFS_NCM \
    -e USB_ACM -e USB_NET_DRIVERS -e USB_USBNET -e USB_NET_CDC_NCM -e VIRTIO_CONSOLE -e VIRTIO_BLK -e VIRTIO_NET \
    -e IP_PNP -e IP_PNP_DHCP -e EXT4_FS
# Leave out what a virtual machine never uses. This makes the build several times faster.
for o in $(grep -oE '^CONFIG_(ARCH_[A-Z0-9_]+|DRM_[A-Z0-9_]+|SND[A-Z0-9_]*|NET_VENDOR_[A-Z0-9_]+)=[ym]' "$build/.config" |
    sed 's/^CONFIG_//; s/=.*//' | grep -vE '^(DRM_VIRTIO_GPU|DRM_FBDEV_EMULATION|ARCH_(HAS|HAVE|WANT|USE|SUPPORT|SELECT|ENABLE|KEEP|MMAP|DMA|SPARSEMEM|SUSPEND|HIBERNATION|FORCE|BINFMT|CORRECT|INLINE|STACKWALK|PROC|DEFAULT|FLATMEM|NR)_?.*)$'); do
    echo "-d $o"
done | xargs "$src/scripts/config" --file "$build/.config" -d SOUND -d MEDIA_SUPPORT -d WLAN -d BT -d MTD -d INFINIBAND \
    -d STAGING -d IIO -d CAN -d NFC -d XEN -d ACPI -e DRM -e DRM_VIRTIO_GPU -e INPUT_EVDEV -e VIRTIO_INPUT
make -s -C "$src" O="$build" olddefconfig
make -C "$src" O="$build" -j"${JOBS:-$(nproc)}" Image
