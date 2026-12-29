#!/bin/sh
# Runs on the phone, as root: switches charging on, notes it every 20 s, and switches it off for good when the battery reaches 45 degrees
# or a reading fails. It ends when the battery is full, or after 14 hours. The driver has its own limits besides (kernel/patches/0005).
#   tools/devuan-shell.py --put tools/charge-watch.sh /run/charge-watch.sh
#   setsid sh /run/charge-watch.sh </dev/null >/dev/null 2>&1 &      stop: rm /run/charge-watch.on
# Log: time, %, mV, mA (into the battery: positive), tenths of a degree, state, USB port and its limit in mA
b=/sys/class/power_supply/battery u=/sys/class/power_supply/usb; log=/var/log/old-phone/charging.log
control=/sys/module/pm7250b_charger/parameters/control
say() { echo "$(date '+%F %T') $*" >>$log; sync $log; }
off() { echo 0 >$control; rm -f /run/charge-watch.on; say "off: $*"; exit; }
trap 'off stopped' TERM INT HUP
touch /run/charge-watch.on; echo 1 >$control; say on
full=0 end=$(($(date +%s) + 50400))
while [ "$(date +%s)" -lt $end ]; do
    sleep 20
    [ -e /run/charge-watch.on ] || off 'asked to stop'
    t=$(cat $b/temp) && mv=$(cat $b/voltage_now) && ma=$(cat $b/current_now) && [ -n "$t" ] || off 'a reading failed'
    s=$(cat $b/status)
    say "$(cat $b/capacity) $((mv / 1000)) $((ma / 1000)) $t $s $(sed 's/.*\[\(.*\)\].*/\1/' $u/usb_type) $(($(cat $u/input_current_limit) / 1000))"
    [ "$t" -lt 450 ] || off 'too warm'
    [ "$s" = Full ] && full=$((full + 1)) || full=0
    [ $full -lt 15 ] || off full
done
off 'time is up'
