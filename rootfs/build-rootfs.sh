#!/usr/bin/env bash
# Builds the phone's Devuan root filesystem as out/rootfs.ext4, without root rights. It touches no phone and
# no card.
#   rootfs/build-rootfs.sh [--size SIZE]     image size, default 3G; it grows to fill the card at first start
# Login: SSH with the key private/ssh/old-phone, or on the USB serial port as "phone" with the password in
# private/rootfs-password. Both are made on the first run. The image holds the public key and the hash only.
set -euo pipefail
size=3G
while (($#)); do
    case $1 in
        --size) size=${2:?}; shift 2 ;;
        *) sed -n '2,6s/^# //p' "$0" >&2; exit 2 ;;
    esac
done
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
here=$root/rootfs private=$root/private
# The Australian mirror is much faster here. The phone itself uses deb.devuan.org.
mirror=${MIRROR:-http://au.deb.devuan.org/merged}
devuan_keys=/usr/share/keyrings/devuan-archive-keyring.gpg
pivuan_keys=$here/keys/pivuan-archive-keyring.gpg
pivuan_fingerprint=34EA4F115D83793B6C8031554769929F204B18CD

# The key of the web browser's repository, as https://dl.brave.com/install.sh fetches it
brave_keys=$here/keys/brave-browser-archive-keyring.gpg
[[ $(gpg --batch --show-keys --with-colons "$brave_keys" 2>/dev/null | sed -n 's/^fpr:*\([0-9A-F]*\):/\1/p' | sort | xargs) == \
    '47D32A74E9A9E013A4B4926C68D513D36A73CD96 B2A3DCA350E67256740DF904DE4EC67BE4B0DCA0 DBF1A116C220B8C7164F98230686B78420038257' ]] ||
    { echo 'The Brave keys are not the expected ones.' >&2; exit 1; }

gpg --batch --show-keys --with-colons "$pivuan_keys" 2>/dev/null | grep -q "^fpr:*$pivuan_fingerprint:" ||
    { echo 'The Pivuan key is not the expected one.' >&2; exit 1; }

umask 077
mkdir -p "$private/ssh"
[[ -e $private/ssh/old-phone ]] || ssh-keygen -q -t ed25519 -N '' -C old-phone -f "$private/ssh/old-phone"
[[ -s $private/rootfs-password ]] || openssl rand -hex 6 >"$private/rootfs-password"
umask 022
cache=$root/out/apt-cache
mkdir -p "$cache"

work=$(mktemp -d "$root/out/rootfs.XXXXXX")
chmod 755 "$work"
trap '"$root/tools/in-arm64.sh" rm -rf "$work"' EXIT
mkdir -p "$work/in/keys"
cp -a "$here/overlay" "$work/in/"
cp "$pivuan_keys" "$work/in/keys/"
cp "$private/ssh/old-phone.pub" "$work/in/authorized_keys"
mkdir "$work/in/debs"
for p in old-phone-rmtfs 81voltd q6voiced old-phone-app pivuan-player pivuan-camera libcamera0.8 libcamera-ipa gstreamer1.0-libcamera pivuan-long-press jwm jgmenu modemmanager libmm-glib0; do
    d=("$root/out/packages/${p}"_*.deb)
    [[ ${#d[@]} = 1 && -s ${d[0]} ]] || { echo "There must be one package $p in out/packages (packages/build.sh)." >&2; exit 1; }
    cp "${d[0]}" "$work/in/debs/"
done
openssl passwd -6 -stdin <"$private/rootfs-password" >"$work/in/password-hash"
# This computer's time zone, or TIMEZONE.
zone=${TIMEZONE:-$(readlink -f /etc/localtime | sed 's|^/usr/share/zoneinfo/||')}
[[ -f /usr/share/zoneinfo/$zone ]] || zone=UTC
echo "$zone" >"$work/in/timezone"
packages=$(sed 's/#.*//' "$here/packages.list" | xargs | tr ' ' ',')

cat >"$work/in/configure" <<'S'
#!/bin/sh
# Runs inside the new system, once the packages are installed.
set -eu
in=/run/old-phone-in
# Our own packages. dpkg stops here when something they need is not in packages.list.
dpkg -i --force-confold $in/debs/*.deb
useradd -m -s /bin/bash -G sudo,audio,video,input,render,netdev,plugdev,dialout phone
usermod -p "$(cat $in/password-hash)" phone
usermod -p '*' root
for h in /root /home/phone; do
    install -d -m 700 $h/.ssh
    install -m 600 $in/authorized_keys $h/.ssh/authorized_keys
done
chown -R phone:phone /home/phone/.ssh
ln -sf "/usr/share/zoneinfo/$(cat $in/timezone)" /etc/localtime
cp $in/timezone /etc/timezone
echo 'en_AU.UTF-8 UTF-8' >/etc/locale.gen
locale-gen >/dev/null
echo 'LANG=en_AU.UTF-8' >/etc/default/locale
# A login on the USB serial port. The kernel has no spare text consoles, so one on the screen is enough.
sed -i -E 's/^([2-6]:23:respawn:.*getty.*)$/#\1/' /etc/inittab
# The phone's own screen logs in by itself and starts the desktop (etc/profile.d/old-phone-desktop.sh).
sed -i -E 's/^(1:2345:respawn:.*getty) (.*)$/\1 --autologin phone \2/' /etc/inittab
grep -q '^1:.*--autologin phone' /etc/inittab
echo 'GS0:2345:respawn:/sbin/getty -L ttyGS0 115200 vt100' >>/etc/inittab
# Brave starts through Pivuan's launcher, so that the keyboard comes up in web pages. Its updates go to the .distrib file.
dpkg-divert --quiet --add --rename --divert /usr/bin/brave-origin-stable.distrib /usr/bin/brave-origin-stable
install -m 755 /usr/lib/old-phone/pivuan-brave /usr/bin/brave-origin-stable
# This file makes every ALSA program ask PulseAudio first, the bell and the call's mixer too: they must not wait for it.
dpkg-divert --quiet --add --rename --divert /etc/alsa/99-pulse.conf.off /etc/alsa/conf.d/99-pulse.conf
# For usr/share/glib-2.0/schemas/90_old-phone.gschema.override
/usr/lib/aarch64-linux-gnu/glib-2.0/glib-compile-schemas /usr/share/glib-2.0/schemas
update-rc.d old-phone-firstboot defaults
update-rc.d old-phone-usb defaults
update-rc.d old-phone-splash defaults
# It would end the splash before the desktop is there.
update-rc.d pivuan-splash disable
chmod 600 /etc/NetworkManager/system-connections/*.nmconnection   # or NetworkManager ignores them
for s in old-phone-sound old-phone-modem modemmanager 81voltd q6voiced; do update-rc.d $s defaults; done
# The host keys belong to one phone, not to the image: old-phone-firstboot makes them.
rm -f /etc/ssh/ssh_host_*
# The card has no other system; a random ID is made at first start.
rm -f /var/lib/dbus/machine-id /etc/machine-id
S

# --mode=root is the root of in-arm64.sh's private namespace, not of this computer.
# Downloaded packages are kept in out/apt-cache; apt still checks each against the signed index.
# shellcheck disable=SC2016
"$root/tools/in-arm64.sh" mmdebstrap --mode=root --architectures=arm64 --variant=minbase \
    --include="$packages" --keyring="$devuan_keys" \
    --aptopt='APT::Install-Recommends "false"' \
    --setup-hook='mkdir -p "$1/etc/apt/preferences.d" "$1/usr/share/keyrings" "$1/run/old-phone-in"' \
    --setup-hook="cp '$work/in/overlay/etc/apt/preferences.d/old-phone' \"\$1/etc/apt/preferences.d/\"" \
    --setup-hook="cp '$pivuan_keys' '$brave_keys' \"\$1/usr/share/keyrings/\"" \
    `# The splash takes the place of bootlogd, which is in the base set and which plymouth cannot be with.` \
    --customize-hook='APT_CONFIG="$MMDEBSTRAP_APT_CONFIG" apt-get --yes install plymouth plymouth-label pivuan-plymouth-theme bootlogd-' \
    --customize-hook="cp -R '$work/in/.' \"\$1/run/old-phone-in/\"" \
    --customize-hook="cp -R --no-preserve=ownership '$work/in/overlay/.' \"\$1/\"" \
    --customize-hook='rm -f "$1/etc/apt/sources.list" "$1/etc/apt/sources.list.d/0000"* "$1/etc/apt/sources.list.d/main"*' \
    --customize-hook='chroot "$1" sh /run/old-phone-in/configure' \
    --customize-hook='rm -rf "$1/run/old-phone-in"' \
    --skip=download/empty --skip=essential/unlink \
    --setup-hook='mkdir -p "$1/var/cache/apt/archives"' \
    --setup-hook="find '$cache' -name '*.deb' -exec cp -t \"\$1/var/cache/apt/archives/\" {} +" \
    --customize-hook="find \"\$1/var/cache/apt/archives\" -maxdepth 1 -name '*.deb' -exec cp -u -t '$cache' {} +" \
    excalibur "$work/root" \
    "deb $mirror excalibur main contrib non-free non-free-firmware" \
    "deb $mirror excalibur-security main contrib non-free non-free-firmware" \
    "deb $mirror excalibur-updates main contrib non-free non-free-firmware" \
    "deb [signed-by=$pivuan_keys] https://rations.github.io/pivuan excalibur main" \
    "deb [signed-by=$brave_keys] https://brave-browser-apt-release.s3.brave.com stable main"

status=$work/root/var/lib/dpkg/status
awk '/^Package:/{p=$2} /^Status:/{s=$NF} /^Version:/{if (s == "installed") print p, $2}' "$status" |
    sort >"$root/out/rootfs.packages"
if grep -E '^(systemd|systemd-sysv|rmtfs) ' "$root/out/rootfs.packages"; then
    echo 'A blocked package was installed (above). No image was made.' >&2; exit 1
fi
rm -f "$root/out/rootfs.ext4"
"$root/tools/in-arm64.sh" /usr/sbin/mke2fs -q -t ext4 -L oldphone -d "$work/root" "$root/out/rootfs.ext4" "$size"
echo "$(wc -l <"$root/out/rootfs.packages") packages, listed in out/rootfs.packages"
ls -lsh "$root/out/rootfs.ext4"
