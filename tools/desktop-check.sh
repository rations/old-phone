#!/bin/sh
# Runs on the phone, as root: writes /run/session.env (to start programs in the owner's desktop), then shows the desktop's programs,
# touch devices, last messages, and whether the on-screen keyboard is showing. Its output can hold private things.
tr '\0' '\n' </proc/$(pgrep -xo jwm)/environ | grep -E '^(DISPLAY|XAUTHORITY|HOME|GTK_MODULES|NO_AT_BRIDGE)=' | sed "s/=/='/; s/\$/'/; s/^/export /" >/run/session.env
tr '\0' '\n' </proc/$(pgrep -xo phone-app)/environ | grep -E '^DBUS_SESSION' | sed "s/=/='/; s/\$/'/; s/^/export /" >>/run/session.env
chmod 644 /run/session.env; . /run/session.env
ps -o pid,ppid,etimes,stat,args -u phone | grep -v 'bash\|\[' | cut -c1-110
xinput list --short
wmctrl -l 2>/dev/null | cut -c1-60
tail -8 /home/phone/.desktop.log | cut -c1-160
dmesg | grep -v 'ipa_\|invalid freq' | tail -8 | cut -c1-140
cat >/run/v.sh <<'K'
. /run/session.env
dbus-send --session --print-reply=literal --dest=org.onboard.Onboard /org/onboard/Onboard/Keyboard org.freedesktop.DBus.Properties.GetAll string:org.onboard.Onboard.Keyboard | tr '\n' ' '; echo
K
su phone -c 'sh /run/v.sh'
