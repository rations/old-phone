#!/usr/bin/env bash
# Builds Linux 7.3.7 for the Moto G51 and packs it for "fastboot boot", in out/. It touches no phone.
# The small system inside the kernel is the rescue ramdisk, so its USB shell shows that the kernel works.
# Needs out/linux-7.3.7 (tools/build-kernel.sh) and out/rescue.cpio.gz (tools/make-rescue.sh --ramdisk).
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
src=$root/out/linux-7.3.7
build=$root/out/build-g51
jobs=${JOBS:-$(nproc)}
export ARCH=arm64 CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}
export KBUILD_BUILD_USER=old-phone KBUILD_BUILD_HOST=old-phone
[[ -e $src/.patched && -s $root/out/rescue.cpio.gz ]] || { sed -n '4s/^# //p' "$0" >&2; exit 1; }

# Our own patches, on top of the G62 ones. Each is applied once.
for p in "$root"/kernel/patches/*.patch; do
    done=$src/.applied-${p##*/}
    cmp -s "$p" "$done" && continue
    # An older version of the same patch comes off first.
    [[ ! -e $done ]] || patch -d "$src" -p1 -R --batch --fuzz=0 <"$done"
    patch -d "$src" -p1 --batch --forward --fuzz=0 <"$p"
    cp "$p" "$done"
done

# The touch chip's program, unchanged from this phone's stock firmware (/vendor/firmware/ILITEK_FW_TM_7807S). It is
# built into the kernel, because touch starts before the card is mounted. The images are private for that reason too.
firmware=$root/private/firmware/linux touch=ilitek/ili7807s-tianma.hex
[[ -s $firmware/$touch ]] || { echo "Missing: $firmware/$touch" >&2; exit 1; }
# The Wi-Fi rules of every country (Debian's wireless-regdb, the files signed for the kernel), which it reads just as early.
mkdir -p "$build/firmware/${touch%/*}"
cp -u "$firmware/$touch" "$build/firmware/$touch"; cp -u "$root"/kernel/firmware/regulatory.db{,.p7s} "$build/firmware/"

cp "$root/kernel/dts/sm4350-motorola-cypfq.dts" "$src/arch/arm64/boot/dts/qcom/"
mkdir -p "$build"
cp "${THIRD_PARTY:-$HOME/third_party}/motog62-kernel/kernel.config" "$build/.config.new"
"$src/scripts/config" --file "$build/.config.new" \
    --set-str INITRAMFS_SOURCE "$root/out/rescue.cpio.gz" \
    --disable LOCALVERSION_AUTO --set-str LOCALVERSION '-g51' \
    `# The boot picture as a real display, which XLibre can use; the two drivers exclude each other.` \
    --disable FB_SIMPLE --enable DRM_SIMPLEDRM \
    --enable TOUCHSCREEN_ILITEK_TDDI_SPI \
    --enable DRM_PANEL_ILITEK_ILI7807S --disable DRM_PANEL_NOVATEK_NT36672C \
    --enable CHARGER_PM7250B \
    --enable MMI_UNIT_INFO \
    `# Camera: supplies, focus and light.` \
    --enable REGULATOR_WL2864C --enable VIDEO_DW9719 --enable LEDS_AW36514 --enable VIDEO_S5K3L6 \
    `# For pivuan-long-press, which gives X a pointer of its own.` \
    --enable INPUT_UINPUT \
    `# For a start without text on the screen.` \
    --enable NULL_TTY \
    --set-str EXTRA_FIRMWARE "$touch regulatory.db regulatory.db.p7s" --set-str EXTRA_FIRMWARE_DIR "$build/firmware"
# Left alone when nothing changed, so that a rebuild is quick.
cmp -s "$build/.config.new" "$build/.config.base" || { cp "$build/.config.new" "$build/.config.base"; cp "$build/.config.new" "$build/.config"; }
rm "$build/.config.new"
make -C "$src" O="$build" -s olddefconfig
make -C "$src" O="$build" -j"$jobs" Image qcom/sm4350-motorola-cypfq.dtb
# DEBUG=1: for a kernel that stops early. The stub leaves marks, our own early console shows every start step on
# the screen (the usual screen driver is off, as both would write to the same screen), and each CPU says it is alive.
cmdline='console=tty0 loglevel=7'
# Devuan starts with a splash. The text goes to a console that shows nothing, and still into the log and the record of a crash.
devuan='console=ttynull loglevel=7 logo.nologo vt.global_cursor_default=0 splash'
marks=()
if [[ ${DEBUG:-0} = 1 ]]; then
    cmdline='earlycon=simplefb,0x85200000,1080x2460 keep_bootcon initcall_blacklist=simpledrm_platform_driver_init ignore_loglevel initcall_debug oldphone.alive=1 log_buf_len=1M'
    devuan=$cmdline marks=(--marks)
fi
# After a crash it restarts by itself, to fastboot (see the device tree), after 20 seconds.
# Two images with the same kernel. g51-boot.img stops at the rescue shell. g51-devuan.img goes on to the
# Devuan system on the microSD card.
pack() {   # image, start of the command line, end of it
    "$root/kernel/boot/pack.py" "$build/arch/arm64/boot/Image" "$build/arch/arm64/boot/dts/qcom/sm4350-motorola-cypfq.dtb" \
        "$root/out/$1" "${marks[@]}" \
        --cmdline "$2 panic=20 clk_ignore_unused pd_ignore_unused rdinit=/init androidboot.device=cypfq${3:+ $3}"
    ls -l "$root/out/$1"
}
pack g51-boot.img "$cmdline"
pack g51-devuan.img "$devuan" oldphone.root=4784000.mmc
