#!/usr/bin/env bash
# Starts Devuan on the G51 from memory (fastboot boot) and waits until it is on USB. It writes nothing to the phone.
#   tools/start-devuan.sh [IMAGE]     default out/g51-devuan.img. The phone must be in fastboot, or running our Devuan.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
image=${1:-$root/out/g51-devuan.img}
on_usb() { grep -qs "$1" /sys/bus/usb/devices/*/product; }
phones() { fastboot devices | awk 'NF {print $1}'; }
if on_usb 'old-phone Devuan'; then
    echo 'Restarting Devuan.'
    "$root/tools/devuan-shell.py" '{ setsid sh -c "sleep 2; reboot" >/dev/null 2>&1 </dev/null & }' >/dev/null
fi
for ((i = 0; i < 40; i++)); do [[ -z $(phones) ]] || break; sleep 1; done
serial=$(phones)
[[ $(wc -w <<<"$serial") == 1 ]] || { echo 'There is not exactly one phone in fastboot.' >&2; exit 1; }
[[ $(fastboot -s "$serial" getvar product 2>&1 | awk '/^product:/ {print $2}') == cypfq ]] || { echo 'This is not the G51.' >&2; exit 1; }
fastboot -s "$serial" boot "$image" 2>&1 | grep -iE 'fail|Booting'
for ((i = 0; i < 20; i++)); do [[ -n $(phones) ]] || break; sleep 1; done
for ((i = 0; i < 100; i++)); do
    for name in 'old-phone Devuan' 'old-phone rescue'; do on_usb "$name" && { echo "$name is on USB after ${i}s"; exit 0; }; done
    [[ -z $(phones) ]] || { echo 'The phone is back in fastboot: it crashed.' >&2; exit 1; }
    sleep 1
done
echo 'Nothing on USB after 100 seconds.' >&2; exit 1
