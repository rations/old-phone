#!/usr/bin/env bash
# Sends private/radio-files.tar.gz (tools/make-radio-files.sh) to the Devuan on the phone, over the USB cable: the
# modem's firmware, and copies of its settings. It writes only to the microSD card. The settings hold this phone's IMEI
# and calibration, so keep that card private.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
sh=$root/tools/devuan-shell.py
"$sh" 'tr "\0" "\n" </proc/device-tree/compatible' | grep -qx motorola,cypfq || { echo 'This is not the G51.' >&2; exit 1; }
"$sh" --put "$root/private/radio-files.tar.gz" /root/radio.tgz
# /lib is a link to usr/lib, which tar must keep.
"$sh" 'umask 077; tar -C / --keep-directory-symlink -xzf /root/radio.tgz 2>/dev/null && [ -s /lib/firmware/qcom/sm4350/motorola/cypfq/modem.mdt ] && [ -L /lib ] && chmod 700 /var/lib/old-phone/radio && echo INSTALLED; rm -f /root/radio.tgz; sync' | grep INSTALLED
