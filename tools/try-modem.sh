#!/usr/bin/env bash
# Tests a start of the modem, step by step. (Re)starts Devuan if needed, runs commands on the phone while the kernel
# messages and a clock tick stream to private/hw/modem-1/NAME.txt, so the last moment before a reset is kept.
#   tools/try-modem.sh NAME SECONDS 'commands' [LINES]
# Functions for the commands:  dsp adsp; dsp cdsp   start those processors
#   blank "modem_fs1 modem_fs2"   offer blank copies of these settings (in memory)
#   without modem_pr/so/821_0_0.mbn   hide a firmware file until the next "restore"
#   modem   start the modem with its helpers, wait 20 s, ask for its mode and SIM state (no numbers)
# Example, works:  tools/try-modem.sh real 40 'modem'
# Example, resets the phone, as the modem does not get the unit record:  tools/try-modem.sh reset 40 'UNIT=no; modem'
# After a reset the file stays hidden: run "restore" next time. The logs can hold private data: keep them in private/.
set -euo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
mkdir -p private/hw/modem-1; out=private/hw/modem-1/$1.txt
if ! grep -qs 'old-phone Devuan' /sys/bus/usb/devices/*/product; then
    for ((i = 0; i < 30; i++)); do [[ -z $(fastboot devices | awk NF) ]] || break; sleep 1; done
    tools/start-devuan.sh
fi
tools/devuan-shell.py "date -s @$(date +%s) >/dev/null; dmesg -n 8; mkdir -p /var/log/old-phone" >/dev/null
tools/devuan-shell.py --follow "$2" "$out" 'F=/var/lib/old-phone/radio; E=$F/efs; W=/lib/firmware/qcom/sm4350/motorola/cypfq; H=/root/hidden
say() { echo "STEP $*" >/dev/kmsg; }
rp() { for r in /sys/class/remoteproc/*; do case $(cat $r/firmware) in */$1.mdt) echo $r;; esac; done; }
dsp() { say $1; echo start >$(rp $1)/state; sleep 3; echo "$1 $(cat $(rp $1)/state)"; }
blank() { E=/run/efs; rm -rf $E; mkdir -m 700 $E; cp -L $F/efs/* $E/; for f in $1; do head -c $(stat -Lc %s $F/efs/$f) /dev/zero >$E/$f; done; }
without() { mkdir -p $H/$(dirname $1); mv $W/$1 $H/$1; }
restore() { [ ! -d $H ] || { cp -a $H/. $W/ && rm -rf $H; sync; }; }
tftp() { rm -rf /run/old-phone-tftp /tmp/tqftpserv; mkdir -m 700 /run/old-phone-tftp; cp -r $F/mpss/. /run/old-phone-tftp/; ln -sfn /run/old-phone-tftp /tmp/tqftpserv; stdbuf -oL -eL $(command -v tqftpserv) 2>&1 </dev/null | sed -u "s/^/TFTP /" & }
rmt() { stdbuf -oL -eL /usr/lib/old-phone/rmtfs -r -v -o $E 2>&1 </dev/null | sed -u "s/^/RMTFS /" & }
unit() { [ "$UNIT" = no ] || [ -e /run/old-phone-unit-info ] || { cat $F/unit-info.bin >/dev/mmi_unit_info && touch /run/old-phone-unit-info; }; }
modem() { unit; R=$(rp modem); say modem; echo start >$R/state; tftp; sleep 2; say rmtfs; rmt; sleep 20; say end; timeout 3 qrtr-lookup | wc -l; cat $R/state; timeout 8 qmicli -d qrtr://0 --dms-get-operating-mode; timeout 8 qmicli -d qrtr://0 --uim-get-card-status | grep -E "Slot|state|type"; }
(dmesg -w | tail -n +$(dmesg | wc -l)) & D=$!; (while sleep .1; do echo "t$(cut -d" " -f1 /proc/uptime)"; done) & T=$!
'"$3"'; kill $T $D'
grep -aviE 'serial|imei|bootargs' "$out" | grep -av RMTFS | awk '/^t[0-9.]+\r?$/{l=$0; next} {if(l){print l; l=""} print} END{print "last tick " l}' | cut -c1-190 | tail -n "${4:-50}"
