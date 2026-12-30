# Sources

Read-only copies, fetched 2026-12-28. The build scripts look for them in `~/third_party`; set `THIRD_PARTY` to use another folder.
Update a commit here whenever a copy is moved to a newer one.

| Folder | From | Commit | Licence file |
|---|---|---|---|
| `motog62-kernel` | git.slopcode.blog/claude/motog62-kernel | `c04fe73cbc19619e13543fa461e073f5223c3a89` | none |
| `motog62-notes` | git.slopcode.blog/claude/motog62-notes | `6145c78e6251a0b67eee283437d088ef5a776afd` | none |
| `motog62-bringup` | git.slopcode.blog/claude/motog62-bringup | `675907cbc104115ab3cdc8d4ca399d2dd1bec224` | none |
| `motog62-nixos` | git.slopcode.blog/claude/motog62-nixos | `fcf6d97b4e371da35725f17b96a9d8ba351e18fd` | none |
| `linux-motorola-pnangn` | github.com/ckwastaken/linux-motorola-pnangn | `d54bc5033b76e4b2d49e860c05430849dff00af0` | yes |
| `borneo-mainline` | github.com/jaydens-tasty-slop/borneo-mainline | `d76a9bda5593f0ced95c9e85afcdf97690542e9d` | none |
| `pivuan` | github.com/rations/pivuan | `61bf03a0aca19d6cd29e13e1e91cfc1c523dd618` | yes |
| `81voltd` | gitlab.postmarketos.org/modem/81voltd | `41925112e6075cc6bde66d7ea36b2074e6f605bd` | yes |
| `q6voiced` | gitlab.postmarketos.org/postmarketOS/q6voiced | `21061751b80850e37de371d61a039cc2297999e0` | yes |
| `imsd` | forgejo.catcrafts.net/Catcrafts/imsd | `c3b7d01d433b5aca7e50cc5468dc11cd5646c44c` | yes |
| `android_kernel_motorola_sm6375` | github.com/LineageOS (branch `lineage-23.2`, no history) | `c63a2b5a1b970f8b9a231ea6a536a14bad15eab2` | yes |
| `linux-7.3.7-dl` | cdn.kernel.org, `linux-7.3.7.tar.xz` | SHA-256 `c4cbb90c12f90d59e49320b9ab0b5e7b7de0c15dd56ede5bc0c81ba16b30e59d`, checked | yes |
| `debian-src/rmtfs_1.1.orig.tar.gz` | deb.debian.org, trixie | SHA-256 `3d9d37cd573a44acf9c10897b59a3f9a359c0bcf2f02d9e2b4605f6cdf4ed5c5`, checked | yes |
| `debian-src/modemmanager_1.24.0.orig.tar.xz` | deb.debian.org, trixie | SHA-256 `63ded4c0f3936bb0db5ae35ef1dfd57c5d5b4dd8a5cdaa7fb2182255218c9168`, checked | yes |
| `debian-src/modemmanager_1.24.0-1+deb13u1.debian.tar.xz` | deb.debian.org, trixie | SHA-256 `0362e74213576b3f830b344f139407843a6caf6b9ae892c5a085a340da6999f2`, checked | yes |
| `jwm_2.4.6.orig.tar.gz` | deb.devuan.org, excalibur | SHA-256 `adfdfc6c866852e970145ace58d6adbe3e4722c9413a90b22f8560620391ac7a` | yes |
| `jwm_2.4.6-2.debian.tar.xz` | deb.devuan.org, excalibur | SHA-256 `91955e1574eef374dbe0447944a49da0593e655b8c7396dd0b720a5f734508bc` | yes |
| `jgmenu_4.5.0.orig.tar.gz` | deb.devuan.org, excalibur | SHA-256 `523d7f7a2225f4d2cc9772c44bcc661518d99ccc478bd0d099b0b157917304b1` | yes |
| `jgmenu_4.5.0-1.debian.tar.xz` | deb.devuan.org, excalibur | SHA-256 `6c639c32daab59a52b4c20a7103c5c0f18e8d94ddbc45f2c1715b8af7fba1ad7` | yes |
| `libcamera_0.8.0.orig.tar.gz` | deb.debian.org, trixie-backports | SHA-256 `89a7b743ac8660d9b53f58e4647be1d96c0b572f8a4bb0625806b5673ff493a5` | yes |
| `libcamera_0.8.0-4~bpo13+1.debian.tar.xz` | deb.debian.org, trixie-backports | SHA-256 `deda51c6e0024f6d3d9e7bf65de998ce483fa7d2dace382b9559dc02d8a780a5` | yes |

The `motog62-*`, `linux-motorola-pnangn` and `borneo-mainline` projects were largely written by AI and are for other
phones. Read their scripts before use. Where there is no licence file, use kernel changes under GPL-2.0, as part of the
kernel, and write our own version of any script rather than publishing a copy.

## Where to look

| Topic | File |
|---|---|
| Kernel changes, including call audio (`q6voice`) | `motog62-kernel/linux-7.3.7-rhodec-full.diff` |
| How the G62 was brought up, in order | `motog62-notes/NOTES.md` |
| Working VoLTE call | `motog62-notes/NOTES.md`, search for "VoLTE WORKS" |
| Call audio routing | `motog62-notes/call-audio-research.md` |
| Steps that make the modem register | `motog62-notes/NOTES.md`, search for "Manual steps that made it register" |
| Boot image packing | `motog62-bringup/swap-pack-v3.sh`, `linux-motorola-pnangn/scripts/pack-pnangn-boot.py` |
| Starting a system from microSD | `linux-motorola-pnangn/scripts/initramfs-init.sh` |
| ModemManager fixes | `motog62-nixos/patches/modemmanager-*.patch` |
| Sound profiles (UCM) | `motog62-nixos/ucm2/Motorola/rhodec` |
| JWM, with our fixes for taps and the clock | Devuan's source package `jwm` 2.4.6-2 and `packages/patches/jwm` |
| jgmenu, with our fix for taps | Devuan's source package `jgmenu` 4.5.0-1 and `packages/patches/jgmenu` |
| libcamera, with this phone's sensor and fixes | Debian's source package `libcamera` 0.8.0-4~bpo13+1 and `packages/patches/libcamera` |
| Front camera S5K3L6, half size and names of registers | `drivers/media/i2c/s5k3l6xx.c` in source.puri.sm/Librem5/linux, branch `pureos/byzantium`, read 2026-12-30; GPL-2.0 |
| Our own Devuan, XLibre and keyboard packaging | [Pivuan](https://github.com/rations/pivuan) and its [build repository](https://github.com/rations/build) |

## Small files kept in this project
| File | From |
|---|---|
| `kernel/firmware/regulatory.db`, `.p7s` | Debian `wireless-regdb` 2026.09.03-1~deb13u1, the "upstream" pair; ISC licence |
| `rootfs/overlay/usr/lib/firmware/ath10k/WCN3990/hw1.0/firmware-5.bin` | gitlab.com/kernel-firmware/linux-firmware, `ath10k/WCN3990/hw1.0`, fetched 2026-12-29; 60 bytes that only describe the firmware |
| `rootfs/overlay/usr/local/share/icons/Pivuan/scalable/status/battery-*.svg` | github.com/rations/pivuan, `icon-theme`: Haiku's battery icons (Copyright Haiku, Inc. and contributors, MIT licence), with a lightning bolt or cross added here |
| `rootfs/overlay/usr/share/plymouth/themes/old-phone/old-phone.script` | github.com/rations/pivuan, `plymouth-theme` 1.0.1, with another size, place and background |
