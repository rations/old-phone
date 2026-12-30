#!/usr/bin/env bash
# Boots a copy of out/rootfs.ext4 in QEMU and checks it over SSH. It touches no phone. The kernel is the generic
# one in out/build-qemu, so this tests Devuan and our init scripts, not the phone's hardware.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
out=$root/out
qemu=${QEMU:-$(command -v qemu-system-aarch64 || echo "$out/host/qemu/usr/bin/qemu-system-aarch64")}
work=$(mktemp -d "$out/test-rootfs.XXXXXX")
pid=''
trap '[[ -z $pid ]] || kill "$pid" 2>/dev/null || true; rm -rf "$work"' EXIT
port=$((20000 + RANDOM % 10000))
cp --sparse=always --reflink=auto "$out/rootfs.ext4" "$work/disk"
truncate -s +1G "$work/disk"    # a bigger card, so that growing the filesystem is tested
# "ip=dhcp" gives the virtual network card an address without changing the image.
"$qemu" -M virt -cpu cortex-a72 -smp 4 -m 2048 -display none -no-reboot \
    -kernel "$out/build-qemu/arch/arm64/boot/Image" \
    -append 'console=ttyAMA0 root=/dev/vda rw ip=dhcp' \
    -drive "file=$work/disk,format=raw,if=none,id=d,cache=unsafe" -device virtio-blk-pci,drive=d \
    -netdev "user,id=n,restrict=on,hostfwd=tcp:127.0.0.1:$port-:22" -device virtio-net-pci,netdev=n \
    -serial "file:$work/console" >"$work/qemu" 2>&1 &
pid=$!
run() {
    ssh -q -i "$root/private/ssh/old-phone" -p "$port" -o StrictHostKeyChecking=no -o ConnectTimeout=5 \
        -o UserKnownHostsFile=/dev/null -o IdentitiesOnly=yes root@127.0.0.1 "$@"
}
up=0
for ((i = 0; i < 45; i++)); do
    kill -0 "$pid" 2>/dev/null || break
    run true 2>/dev/null && { up=1; break; }
    sleep 2
done
if ((!up)); then echo 'FAIL: no SSH login' >&2; cat "$work/qemu" >&2; tail -n 60 "$work/console" >&2; exit 1; fi
run sh -s <<'S'
bad=0
# SSH answers before the start has finished, and init starts the login programs after that.
for i in $(seq 30); do pgrep -f '/etc/init.d/rc ' >/dev/null || break; sleep 1; done; sleep 2
check() { if eval "$2" >/dev/null 2>&1; then echo "ok    $1"; else echo "FAIL  $1"; bad=1; fi; }
check 'PID 1 is sysvinit'                 '[ "$(cat /proc/1/comm)" = init ] && dpkg -S "$(readlink -f /proc/1/exe)" | grep -q sysvinit'
check 'systemd is not installed'          '! dpkg -l systemd systemd-sysv 2>/dev/null | grep -q ^ii'
# The image has no package lists, so offer apt a made-up repository that has the blocked packages.
mkdir -p /tmp/repo
for p in rmtfs systemd harmless; do
    printf 'Package: %s\nVersion: 99\nArchitecture: arm64\nMaintainer: x\nFilename: ./x\nSize: 1\nDescription: x\n\n' $p
done >/tmp/repo/Packages
echo 'deb [trusted=yes] file:/tmp/repo ./' >/tmp/repo/list
candidate() { LC_ALL=C apt-cache -o Dir::Etc::sourcelist=/tmp/repo/list -o Dir::Etc::sourceparts=- policy "$1" | sed -n 's/^ *Candidate: //p'; }
apt-get -qq -o Dir::Etc::sourcelist=/tmp/repo/list -o Dir::Etc::sourceparts=- update
check 'rmtfs is not installed'            '! dpkg -l rmtfs 2>/dev/null | grep -q ^ii'
check 'apt refuses rmtfs and systemd'     '[ "$(candidate harmless)/$(candidate rmtfs)/$(candidate systemd)" = "99/(none)/(none)" ]'
check 'XLibre is installed'               'dpkg -l xserver-xlibre-core | grep -q ^ii'
check 'all packages are configured'       '[ -z "$(dpkg --audit)" ]'
check 'our ModemManager, rmtfs, 81voltd'  '[ $(dpkg-query -W -f "\${db:Status-Abbrev}\${Version}\n" modemmanager libmm-glib0 old-phone-rmtfs 81voltd | grep -c "^ii .*+oldphone") = 4 ]'
check 'programs find their libraries'     '! ldd /usr/lib/old-phone/rmtfs /usr/bin/81voltd /usr/sbin/ModemManager /usr/bin/qmicli | grep "not found"'
check 'the bell does not wait for PulseAudio' '[ ! -e /etc/alsa/conf.d/99-pulse.conf ] && [ -e /etc/alsa/99-pulse.conf.off ] && ! grep -rl conf_pulse_hook /etc/alsa/conf.d /etc/asound.conf'
check 'PulseAudio, mpv and the player'     'command -v pulseaudio pactl mpv pivuan-player && python3 -c "import gi; gi.require_version(\"Gtk\", \"3.0\")"'
check 'the camera and its parts'           'l=/usr/bin/pivuan-camera; for p in libcamera x264 libav alsa opengl isomp4 audiofx; do l="$l $(echo /usr/lib/*/gstreamer-1.0/libgst$p.so)"; done; ! ldd $l 2>&1 | grep "not found\|No such" && [ -s /usr/share/libcamera/ipa/softisp/s5kjn1.yaml ] && [ -s /usr/share/libcamera/ipa/softisp/s5k3l6.yaml ]'
check 'rmtfs has no way to write'         '! grep -q by-partlabel /usr/lib/old-phone/rmtfs'
check 'the modem waits to be started'     'service old-phone-modem start && ! pidof rmtfs tqftpserv ModemManager 81voltd'
# Before ModemManager runs: here the cable's other end is this same machine, and ModemManager talks to every serial port.
check 'login on the USB serial port'      'pgrep -f "getty.*ttyGS0"'
check 'D-Bus does not start ModemManager'  '! mmcli -L && ! pidof ModemManager'
check 'without a modem it says so'        '! service old-phone-modem forcestart && ! pidof rmtfs tqftpserv'
check 'ModemManager starts and stops'     'service modemmanager forcestart && sleep 3 && mmcli -L && service modemmanager stop && ! pidof ModemManager'
check '81voltd, modem, ModemManager'      '[ "$(ls /etc/rc2.d | grep -oE "old-phone-modem|modemmanager|81voltd" | tr "\n" " ")" = "81voltd old-phone-modem modemmanager " ]'
check 'phone-status runs'                 'phone-status'
check 'elogind runs'                      'pidof elogind-daemon elogind'
check 'udev runs'                         'pidof udevd'
check 'usb0 is up, 172.16.42.1'           'ip -4 addr show usb0 | grep -q 172.16.42.1/24'
check 'SSH host keys were made here'      'ls /etc/ssh/ssh_host_ed25519_key'
check 'filesystem fills the card'         '[ "$(stat -fc "%b * %S / 1048576" / | xargs expr)" -gt 3300 ]'
check 'storage rule is valid'             'udevadm control --reload'
check 'root password is locked'           'grep -q "^root:\*:" /etc/shadow'
echo "boot order: $(ls /etc/rc2.d | tr '\n' ' ')"
echo "size: $(df -h / | awk 'NR == 2 {print $3 " used"}'), memory used: $(free -m | awk '/^Mem/ {print $3 " MiB"}')"
exit $bad
S
echo PASS
