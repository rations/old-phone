#!/usr/bin/env bash
# Brings the Devuan on the phone up to out/rootfs.packages over the USB cable, without the internet: sends the packages
# that are missing or have another version, from out/packages and out/apt-cache, and installs them. It writes only to
# the microSD card. Run rootfs/build-rootfs.sh first, then this, then tools/push-overlay.sh.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
sh=$root/tools/devuan-shell.py
there=$("$sh" "dpkg-query -W -f '\${db:Status-Status} \${Package} \${Version}\n'" | sed -n 's/^installed //p' | sort)
[[ $(wc -l <<<"$there") -gt 100 ]] || { echo 'Could not read the list of packages on the phone.' >&2; exit 1; }
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
mkdir "$work/debs"
while read -r name version; do
    found=''
    for d in "$root"/out/packages/"$name"_*.deb "$root"/out/apt-cache/"$name"_*.deb; do
        [[ -e $d && $(dpkg-deb -f "$d" Version) == "$version" ]] && { found=$d; break; }
    done
    [[ -n $found ]] || { echo "No package file for $name $version" >&2; exit 1; }
    cp "$found" "$work/debs/"; echo "$name $version"
done < <(comm -13 <(echo "$there") <(sort "$root/out/rootfs.packages"))
n=$(find "$work/debs" -name '*.deb' | wc -l)
((n)) || { echo 'The phone has all packages.'; exit 0; }
tar -C "$work" -cf "$work/debs.tar" debs
"$sh" --put "$work/debs.tar" /root/debs.tar
"$sh" 'cd /root && rm -rf debs && tar xf debs.tar && DEBIAN_FRONTEND=noninteractive dpkg -i --force-confold debs/*.deb >debs.log 2>&1; r=$?; tail -n 3 debs.log; [ $r = 0 ] && [ -z "$(dpkg --audit)" ] && echo INSTALLED || echo "FAIL: see /root/debs.log"; rm -rf debs debs.tar; sync' |
    tee "$work/result" | grep -vE '^$'
grep -q INSTALLED "$work/result"
