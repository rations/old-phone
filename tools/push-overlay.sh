#!/usr/bin/env bash
# Copies rootfs/overlay to the Devuan that runs on the phone, over the USB serial port, so that a changed setting does
# not need a new card. It writes only to the microSD card. Afterwards the desktop starts again.
# Only files that differ are sent. Files that were removed from the overlay stay on the phone.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root/rootfs/overlay"
here=$(find . -type f -printf '%P\n' | sort | xargs sha256sum)
there=$("$root/tools/devuan-shell.py" "cd /; sha256sum $(find . -type f -printf '%P ') 2>/dev/null")
mapfile -t files < <(comm -23 <(sort <<<"$here") <(grep -E '^[0-9a-f]{64} ' <<<"$there" | sort) | cut -c67-)
# The phone writes its own choice into this one (mobile data on or off).
kept=etc/NetworkManager/system-connections/mobile-data.nmconnection
if grep -q "  $kept\$" <<<"$there"; then mapfile -t files < <(printf '%s\n' "${files[@]}" | grep -vxF -e "$kept" -e ''); fi
((${#files[@]})) || { echo 'Nothing has changed.'; exit 0; }
printf 'Sending %s\n' "${files[@]}"
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
tar --owner=0 --group=0 -czf "$work/t" "${files[@]}"
sum=$(sha256sum <"$work/t" | cut -c1-64)
commands=('rm -f /root/push')
while read -r line; do commands+=("echo $line >>/root/push"); done < <(base64 -w 3000 "$work/t")
"$root/tools/devuan-shell.py" "${commands[@]}" \
    "base64 -d /root/push >/root/push.t; rm /root/push; if [ \$(sha256sum </root/push.t | cut -c1-64) = $sum ]; then tar -C / -xzf /root/push.t 2>/dev/null; /usr/lib/aarch64-linux-gnu/glib-2.0/glib-compile-schemas /usr/share/glib-2.0/schemas; sync; pkill -x jwm; echo COPIED; else echo 'FAIL: damaged on the way'; fi; rm /root/push.t" |
    grep -E 'COPIED|FAIL'
