# Hardware: Moto G51 5G (`cypfq`)

## Our phone, as it reports itself (Android, 2026-12-28)

| | |
|---|---|
| Model | moto g51 5G, XT2171-2, `cypfq`, chip `holi`, dual SIM |
| Memory, storage | **6 GB**, 128 GB. The G62 boot scripts assume 4 GB |
| Android | 12, build `S2RYAS32.58-13-9-3`, security patch 2022-10-01, software channel `retapac` |
| Baseband | `M4350_HI431_41.1123.01.87R CYPFG_APEMDSDS_CUST` |
| Bootloader | `MBM-3.0-uefi-51fb89de16b-220928`, locked |
| Slot in use | **b**. So the live firmware is `modem_b`, `fsg_b` and so on. The G62 notes say `_a` |
| Loaded drivers | touch `ili9882_mmi`, amp `aw882xx_acf`, codec `wcd937x`, NFC `st21nfc` |
| Radio partitions | `modemst1` sde12, `modemst2` sde13, `fsc` sde14, `persist` sde2, `fsg_a` sdd13, `fsg_b` sdf13 |

**The panel is the Tianma one**, `mdss_dsi_tm_ili7807s_678_fhd_video`, from the kernel command line on 2026-12-28.

## Parts

**Not checked on our phone unless the table above says so.** It comes from Motorola's Android kernel source
(`android_kernel_motorola_sm6375` in [SOURCES.md](SOURCES.md), folder `arch/arm64/boot/dts/vendor/qcom`). Replace each row with what
the real phone reports. "G62" is the Moto G62 5G (`rhodec`) that the kernel patches were written for.

| Part | G51 | G62, for comparison | Source file |
|---|---|---|---|
| Chip | SM4350-AC "holi" (Snapdragon 480+) | same | `holi-cypfq-pvt-overlay.dts` |
| Power chips | PM6125, PMR735A, **PM7250B** | PM6125, PMR735A, **no PM7250B** | `holi-cypfq-common-overlay.dtsi` |
| Screen | 1080x2460, **ILI7807S**, Tianma on our phone (others have CSOT), 4-lane DSI video, **DSC compressed** | 1080x2400, NT36672C | `cypfq-display.dtsi` |
| Screen pins | reset PMR735A GPIO 2, TE GPIO 23, +5.5 V GPIO 84, -5.5 V GPIO 85, 1.8 V L13A | | `cypfq-display.dtsi` |
| Backlight | set by DSI commands, 2 bytes, 8 to 1023 | | `cypfq-display.dtsi` |
| Touch | **Ilitek**, SPI on `qupv3_se0`, 6 MHz, reset GPIO 21, interrupt GPIO 22 | Novatek, SPI | `cypfq-touchscreen.dtsi` |
| Speaker amp | **one** Awinic AW882xx, address 0x34, reset GPIO 58, interrupt GPIO 59 | two AW88261, 0x34 and 0x35 | `holi-audio-wcd9370-aw882xx-acf-overlay.dtsi` |
| Earpiece | **WCD9370 codec**, output EAR (works on our phone) | second AW88261 | as above |
| Codec, mics | WCD9370 | same | as above |
| Charging, gauge | **PM7250B** charger and QG gauge | SGM41542 and CW2217 | `holi-pm6125-moto-common-overlay.dtsi` |
| microSD | `sdhc_2`, detect GPIO 94, L22A and L5A | same controller | `holi-cypfq-common-overlay.dtsi` |
| Internal storage | UFS, L24A and L11A | UFS | `holi-cypfq-common-overlay.dtsi` |
| Buttons | volume up PMR735A GPIO 1, assistant key GPIO 11 | | `holi-cypfq-common-overlay.dtsi` |

## What this means for the port

- **Pins that Linux must never touch: 13 to 16, 45, 46, 56 and 57.** The secure side owns them, and touching one resets the phone (seen on the
  G51). The G62 only has 13 to 16. Source: `holi_reserved_gpios` in Motorola's `pinctrl-holi.c`.
- **Do not reuse the G62's GPIO 84.** It is an amplifier interrupt there and the +5.5 V screen supply here.
- The G62's charger and gauge drivers do not apply. Linux 7.3.7 describes PM7250B (`pm7250b.dtsi`: USB-C, temperature, ADC,
  GPIO) but has **no charger or battery gauge driver for it**: `qcom_smbx.c` lists only PMI8998 and PM660. Ours is
  `kernel/patches/0005-pm7250b-battery-and-charger.patch`: battery readings work, charging was watched for about 35 seconds only.
- Screen: `kernel/patches/0010` and `0011`, **work on our phone** (kernel `#24`, 60 Hz): picture, touch, light off and on. CSOT panels (in other G51s) need their own start commands, from
  `dsi-panel-mot-csot-ili7807s-678-1080x2460-video.dtsi`; ours has the Tianma one only.
- The amp is an AW88261 (chip ID 2113) and works with the mainline `aw88261` driver.
- RAM is 6 GB. The G62 packing scripts write a fixed 4 GB memory map into the device tree, so ours needs its own.

## Boot facts reported for the G62 (check on the G51)

- The bootloader runs a non-stock kernel only from a **header v3** boot image. Version 2 reboots without running it.
- It loads the kernel at an offset mainline does not accept, so the image starts with a small stub (`swap.S`).
- It still reads the device tree from the flashed `vendor_boot` and `dtbo`, so those stay stock. The stub passes ours on.
- The start-up picture is at `0x85200000`, usable as a simple framebuffer.
- Kernel log area for crashes: `0xaf000000`, tested on the G51: the log survives a watchdog reset. (`holi.dtsi` in the source says `0xd0000000`.)

## Stock kernel options (read from our phone, kernel 5.4.161)

- Built in: USB controller and PHY (`USB_DWC3_MSM`, `MSM_QUSB_PHY`), charger and USB-C (`QPNP_SMB5`, `QPNP_USB_PDPHY`), USB serial
  (`USB_CONFIGFS_ACM`), storage (`SCSI_UFS_QCOM`).
- Off: text consoles (`VT`), `/dev/mem`, and bzip2, lzma, xz and lzo ramdisks, and `devtmpfs`. Module signatures are not checked.
