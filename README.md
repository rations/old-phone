# old-phone

Phone calls and text messages on the **Motorola Moto G51 5G** with ordinary Linux and no Android:
[Devuan](https://www.devuan.org/) 6 "excalibur" with sysvinit, the XLibre display server, the JWM desktop and the mainline
Linux 7.3.7 kernel with patches.

> **Do not rely on this for emergency calls.** Calls to emergency numbers are untested and may not work.

This is a working experiment on one phone, not a finished system. There is no image to download: you build it yourself, partly
from files that only your own phone has.

## What works

Tested on one Moto G51 5G (XT2171-2, codename `cypfq`) with a TPG SIM in Australia. Other networks have not been tried.

| Part | State |
|---|---|
| Calls (VoLTE) | Work both ways, with the earpiece and the loudspeaker. On the loudspeaker the other person may hear an echo |
| Text messages | Work both ways |
| Mobile data, Wi-Fi | Work. 4G and 5G can be switched. With both on, everything goes over Wi-Fi |
| Screen and touch | Work at 60 Hz, with brightness and the light off when dark. Only the Tianma panel; some G51s have a CSOT one |
| Phone program | Calls, missed calls, texts, contacts, settings, ringtones (.wav and .mp3), screen lock |
| Desktop | Files (pcmanfm), pictures (Viewnior), screenshots with the power and volume down keys; Pivuan's splash at start and restart; Wi-Fi, signal and battery icons |
| Web browser | Brave Origin, from its makers' repository, drawn by the graphics chip. One finger scrolls; the keyboard comes up by itself. A video in full screen turns the screen |
| Music and videos | [Pivuan Player](apps/pivuan-player/pivuan-player), with mpv. A call or the bell silences all other programs, and they play on afterwards |
| Camera | Main and front camera: photos and video with sound, with [Pivuan Camera](apps/pivuan-camera/pivuan-camera.cpp); focus and light at the back. Wide and macro cameras: not there yet |
| Battery | Readings work. Charging works but has only been watched for short times, and is off after each start |
| Graphics chip | Works (Adreno 619, OpenGL 4.6), up to 650 MHz |
| Sleep (suspend) | Not there yet, so the battery does not last long |
| Bluetooth, GPS, vibration, MMS, tones during a call | Not there yet |
| Clock | Starts in 1970, then set from the mobile network or the internet |

The screen lock has no PIN: it only stops accidental touches.

## How it works

- The bootloader must be unlocked. The kernel is started from the computer with `fastboot boot`, which runs it from memory.
  Devuan is on the microSD card. **Nothing is written to the phone's internal storage**, and a normal start still runs Android.
- For now the phone therefore needs a computer for each start of Linux.
- ModemManager and `81voltd` handle calls, texts and VoLTE; `q6voiced` opens the sound of a call.
- The modem works from *copies* of its settings on the card. The service that hands them out (`rmtfs`) is built without any code
  for writing, and the kernel leaves the internal storage off.
- [`phone/phone.cpp`](phone/phone.cpp) is the phone program, in C++ and GTK 3.

"No Android" does not mean "no closed code": Motorola's firmware for the modem, sound, Wi-Fi and graphics is still loaded, from your own phone.

## Before you start

Read [docs/SAFETY.md](docs/SAFETY.md) first. In short:

- Unlocking erases the phone, needs a key from Motorola, and cannot be fully undone.
- The partitions `modemst1`, `modemst2`, `fsg`, `fsc` and `persist` hold the IMEI and the radio calibration of your one phone.
  Stock firmware does not contain them. Back them up before anything else, and never write to them.
- The folders `private/` and `out/`, and the finished microSD card, hold your IMEI, serial number and Motorola's firmware.
  Git ignores both folders. Do not publish any of it.
- Check first that calls work over VoLTE in Android with your SIM: `tools/phone-report.sh --call` during a call, with Wi-Fi off.

The scripts check for the codename `cypfq`. Do not use the images on another model.

## Building

These are the steps that were used here, on Devuan excalibur (amd64). They have not been repeated from nothing on a second
computer or phone, so expect to have to read the scripts.

**1. Tools**

```sh
sudo apt install adb fastboot mkbootimg mmdebstrap qemu-user qemu-user-binfmt qemu-system-arm uidmap \
    gcc-aarch64-linux-gnu build-essential bc bison flex libssl-dev libelf-dev dwarves device-tree-compiler \
    cpio patchutils pigz openssl
```

Building needs no root rights. Only writing the card does.

**2. Sources.** Fetch those listed in [docs/SOURCES.md](docs/SOURCES.md), at the commits given there, into `~/third_party`, or into
another folder named in `THIRD_PARTY`.

**3. Back up the phone.** Follow [docs/RESCUE.md](docs/RESCUE.md): it starts a small system from memory that can only read, and
`tools/backup.py` copies the partitions into `private/backups/`.

**4. Files from your own phone.** The scripts expect these:

| File | What it is |
|---|---|
| `private/firmware/vendor-files/vendor.img` | the `vendor` partition of the stock firmware, unpacked from `super` as a plain ext4 image |
| `private/firmware/linux/ilitek/ili7807s-tianma.hex` | `/firmware/ILITEK_FW_TM_7807S` from that image, the touch chip's program |
| `private/hw/live.dts` | the device tree the bootloader hands over: `/sys/firmware/fdt` in the rescue system, through `dtc -I dtb -O dts` |
| `private/hw/cmdline.txt` | `/proc/cmdline` in the rescue system |

`tools/make-radio-files.sh` then packs the modem's files. It takes slot b, the one in use on the phone here; check yours with
`tools/phone-report.sh`.

**5. Build**

```sh
tools/build-kernel.sh                # unpacks and patches Linux 7.3.7, and builds the Moto G62 kernel as a check
tools/make-rescue.sh --ramdisk
tools/build-g51.sh                   # out/g51-devuan.img
packages/build.sh                    # our own packages, in out/packages
rootfs/build-rootfs.sh               # out/rootfs.ext4
sudo tools/write-card.sh /dev/sdX    # erases that microSD card; it asks first
```

The Devuan mirror in the scripts is the Australian one. Set `MIRROR=http://deb.devuan.org/merged` to use the general one.
`TIMEZONE` sets the phone's time zone; the default is the computer's. The login is made on the first run: user `phone`, with the
password in `private/rootfs-password`.

The APN for mobile data is Vodafone Australia's. Change it in
[`mobile-data.nmconnection`](rootfs/overlay/etc/NetworkManager/system-connections/mobile-data.nmconnection) for another network.

**6. Test on the computer.** `tools/test-g51-boot.sh`, `tools/test-card-start.sh`, `tools/test-rootfs.sh` and `tools/test-desktop.sh` run
in QEMU. `tools/test-phone-app.py` works the phone program against a pretend modem, `tools/test-player.py` the player with a pretend mpv.
`tools/test-camera.sh` runs on the phone.

## Starting it

1. Put the card in the phone and start the bootloader: `adb reboot bootloader`.
2. Run `tools/start-devuan.sh`. The desktop appears after about 10 seconds.
3. The first time only, send the modem's files: `tools/push-radio-files.sh`.
4. The modem and the sound do not start by themselves yet. In a root shell on the phone, or with
   `tools/devuan-shell.py 'COMMAND'` on the computer, in this order:

```sh
service 81voltd forcestart
service old-phone-sound forcestart
service q6voiced forcestart
sed -i 's/^DATA=no/DATA=yes/' /etc/default/old-phone-modem
service old-phone-modem forcestart
service modemmanager forcestart
```

Finding the network can take several minutes. `/usr/lib/old-phone/ims-status` says when VoLTE is ready.

A restart from Linux ends in the bootloader. From there `fastboot reboot` starts Android.

## What is where

| Folder | Contents |
|---|---|
| [`kernel/`](kernel) | Patches, the G51's device tree, and the boot stub that Motorola's bootloader needs |
| [`packages/`](packages) | Builds our packages: `rmtfs` that can only read, `81voltd`, `q6voiced`, and ModemManager, JWM and libcamera with fixes |
| [`phone/`](phone) | The phone program |
| [`apps/`](apps) | The player and the camera program |
| [`rootfs/`](rootfs) | Builds the Devuan system; `overlay/` holds its settings and init scripts |
| [`tools/`](tools) | Backup, build, start and test scripts |
| [`docs/HARDWARE.md`](docs/HARDWARE.md) | What is inside the phone |
| [`docs/LOG.md`](docs/LOG.md) | What was tried and what happened, with the dead ends |

## Credits

- The SM4350 kernel work for the Moto G62 5G (`motog62-*`), which the kernel here builds on, and the related
  `linux-motorola-pnangn` and `borneo-mainline` projects
- [81voltd](https://gitlab.postmarketos.org/modem/81voltd) and [q6voiced](https://gitlab.postmarketos.org/postmarketOS/q6voiced)
  from the postmarketOS community, ModemManager, and Devuan
- [Pivuan](https://github.com/rations/pivuan): the XLibre and on-screen keyboard packages, and the menu
- Motorola's and LineageOS's published kernel sources, for the hardware facts

Exact sources and versions are in [docs/SOURCES.md](docs/SOURCES.md). Most of the code and documentation here was written with an
AI assistant (Claude) and tested on the phone by its owner.

## Licence

[GNU General Public License, version 2](LICENSE), except:

- a file that names another licence in its first lines, such as the G51's device tree (BSD-3-Clause)
- patches for other programs, in `packages/patches/`: the licence of the program they are for
- the small files from other projects that are listed in [docs/SOURCES.md](docs/SOURCES.md)
