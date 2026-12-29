# Safety

## Emergency calls
Never rely on this phone for 000, and never dial 000 to test it. Use a spare SIM, not your main number.

## What cannot be replaced
`modemst1`, `modemst2`, `fsg` and `fsc` hold the IMEI and the radio calibration of this one phone. `persist` holds sensor
and SIM-lock data. Stock firmware does not contain them. Without a backup, damage to them is permanent.

- Back them up before any modem work, with checksums and a second copy on another disk.
- Our `rmtfs` (`packages/build.sh`) can only read, and only files. It serves copies from the card; the internal storage is off in our
  kernel. Never install Debian's `rmtfs`: its service uses the real partitions. Keep giving `-r`, so that a mix-up stays harmless.
- The card then holds this phone's IMEI and calibration (`/var/lib/old-phone/radio`). Keep it as private as `private/`.
- Keep backups in `private/`. They identify the phone and its owner.

## Partition table
Do not resize, add or rename partitions. On the related Moto G50, editing the table of the main storage was reported to stop
the bootloader from reading it.

## Bootloader
- Unlocking erases the phone. The owner does it, by hand.
- Never relock with anything but complete stock firmware installed: the phone may not boot again.
- Use `fastboot boot`, which runs from RAM. Ask before every `flash`, `erase`, `oem`, `flashing` or `set_active`.

## Battery and sound
- Watch temperature and voltage while charging until the charger driver is proven. Do not leave it charging unattended.
- Start speaker and earpiece tests at the lowest volume, away from the ear.
