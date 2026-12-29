# Rescue system: a root shell that runs only in memory

The radio partitions have to be copied before any modem work, and stock Android gives no root access to read them. This is how we get it
without writing anything to the phone.

**Status: works on the G51 (2026-12-28).** It started, USB came up in 5 seconds, and all 75 partitions and tables were copied and
matched. The fallback described below, for when USB does not come up, was not needed and is still untested on the phone.

## How it works

`fastboot boot` sends an image to the phone's memory and starts it. Our image holds two things:

1. **Motorola's stock kernel for this phone**, taken from the `boot.img` of the stock firmware. It already has the
   drivers for this phone's storage and USB.
2. **Our small ramdisk** (`tools/rescue/`): busybox from Devuan and two scripts. Its `/init` runs instead of Android's.

Android never starts. A restart, or holding the power button, returns to it.

| Part | What it does |
|---|---|
| `tools/rescue/init` | Marks every disk and partition read-only, checks that it worked, and only then starts USB |
| First USB serial port | Root shell. Press Enter to start it |
| Second USB serial port | `tools/rescue/serve`: lists partitions and sends their contents. It has no command that writes |
| `tools/backup.py` | Runs on the computer. Refuses any phone that is not `cypfq`, saves to `private/backups/`, checks every file |
| `tools/make-rescue.sh` | Builds the image |
| `tools/test-rescue.sh` | Tests all of the above in QEMU |

## Why this should work on the G51

| Question | Answer | How sure |
|---|---|---|
| Does the bootloader start such an image? | Yes on the G62 and, by its project's account, the Moto G 5G 2023, both SM4350. Header version 3 is needed. | **Yes, tested on our G51** with header version 3 |
| Does USB work with no Android modules? | The G51's kernel options build in the USB controller, its PHY, the PM7250B charger and USB-C chip, and USB serial. The G62 needed extra modules because its USB-C chip is different. | **Yes, tested on our G51** |
| Does storage work? | The UFS driver is built in | **Yes, tested on our G51** |
| Any surprise? | `devtmpfs` is off, so `/init` makes the device files itself. There is also no text console: **the screen will show nothing useful** | As above |

`tools/phone-report.sh` read these options from the phone through `adb` on 2026-12-28.

If USB does not come up in 20 seconds, `/init` loads the modules that the bootloader adds from the phone's `vendor_boot`,
and asks the USB controller for device mode. If there is still no connection after about three minutes it restarts, back to
Android. So a failure should look like a blank screen and then Android.

## Limits of the read-only protection

- It stops programs from opening a disk for writing. In this 5.4 kernel it does **not** stop the kernel itself: mounting a
  damaged ext4 partition could still write to it. So **never mount anything** in the rescue system, not even `persist`.
- Root in the shell can turn it off. Use the shell for looking only.
- The modem is not started, so the radio partitions are not in use while they are copied.

## Steps

Check the phone's serial number and codename before each `fastboot` step.

1. Get stock firmware and check its checksums and signatures. **Done 2026-12-28, but not the same build:** the phone's
   `S2RYAS32.58-13-9-3` was not found, so this uses the newer `S2RYAS32.58-13-12-5-1-7`, also `RETAPAC` (docs/LOG.md). Its kernel is
   5.4.233 and the phone's is 5.4.161. It has the same options for storage and USB. It starts with the phone's
   older `vendor_boot`.
2. `tools/make-rescue.sh path/to/boot.img`. It refuses an image whose header is not version 3.
3. Install the udev rule, so that no root rights are needed and ModemManager leaves the port alone:
   `sudo cp tools/rescue/60-old-phone.rules /etc/udev/rules.d/ && sudo udevadm control --reload`
4. The owner unlocks the bootloader. This erases the phone.
5. Let Android start once, then restart to the bootloader. Check `fastboot getvar product` and the serial number.
6. `fastboot boot out/rescue-boot.img`. This is not `flash`: nothing is stored.
7. `tools/backup.py`. It copies everything except `super` and `userdata`, the radio partitions first, plus the partition tables.
8. Copy the backup folder to a second disk and run `sha256sum -c SHA256SUMS` there.
9. Restart, and check that Android still starts and still has signal.

If the image does not start at all, stop and look at why. Do not flash anything to get around it.

## Building the QEMU test

`tools/build-qemu-kernel.sh` builds a generic arm64 kernel in `out/build-qemu`. `tools/test-rescue.sh` then connects the
virtual phone's USB to itself, so real USB serial ports are used. It checks that the shell is root, that writing to a partition is
refused, that `backup.py` refuses a phone with another codename, that every saved partition is identical, and that the disk has not changed.
