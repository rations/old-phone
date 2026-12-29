#!/bin/sh
# Runs on the phone, as root: netwatch.sh SECONDS notes registration and signal every 5 s. No SIM numbers.
q() { timeout 5 qmicli -d qrtr://0 "$@" 2>&1; }
end=$(($(cut -d. -f1 /proc/uptime) + $1))
while [ "$(cut -d. -f1 /proc/uptime)" -lt "$end" ]; do
  echo "$(cut -d' ' -f1 /proc/uptime) $(q --nas-get-serving-system | grep -iE 'registration|\[0\]|Description|error' | tr -d '\t' | tr '\n' ' ') $(q --nas-get-signal-info | grep -iE 'RSSI|RSRP|error' | tr -d '\t' | tr '\n' ' ')"
  sleep 5
done
echo end
