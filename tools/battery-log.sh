#!/bin/sh
# Runs on the phone, as root, until the phone stops: once a minute the battery (time, %, mV, uA, tenths of a degree, plugged in)
# to /var/log/old-phone/battery.log. Each line is on the card at once, so it survives a flat battery.
#   tools/devuan-shell.py --put tools/battery-log.sh /run/battery-log.sh
#   setsid sh /run/battery-log.sh </dev/null >/dev/null 2>&1 &
b=/sys/class/power_supply/battery; log=/var/log/old-phone/battery.log
echo "start, up $(cut -d. -f1 /proc/uptime) s, control=$(cat /sys/module/pm7250b_charger/parameters/control)" >>$log
while :; do
  echo "$(date '+%F %T') $(cat $b/capacity) $(($(cat $b/voltage_now) / 1000)) $(cat $b/current_now) $(cat $b/temp) $(cat /sys/class/power_supply/usb/online)" >>$log
  sync $log; sleep 60
done
