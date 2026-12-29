#!/bin/sh
# Runs on the phone, as root, with sound and q6voiced started and no real call: does the microphone still give a signal in a pretend
# call, after each change between earpiece and loudspeaker? Run it before asking anyone for a test call.
#   tools/devuan-shell.py --put tools/test-call-mic.sh /run/m.sh; tools/devuan-shell.py 'sh /run/m.sh'
# It listens before the audio processor's call part: it cannot show what an echo remover makes of the voice.
C=${CALL_SOUND:-/usr/lib/old-phone/call-sound} card=MotorolaG51 bad=0
call() { dbus-send --system --type=signal /org/test org.freedesktop.ModemManager1.Call.StateChanged "int32:$1" "int32:$2" uint32:0; sleep .6; }
tap() { amixer -q -c $card cset name='MultiMedia2 Mixer TX_CODEC_DMA_TX_3' "$1"; }
level() {
    tap 1; timeout 4 arecord -q -D hw:$card,1 -t raw -f S16_LE -r 48000 -c 1 -d 1 /run/mic.raw; tap 0
    db=$(python3 -c '
import array, math
x = array.array("h", open("/run/mic.raw", "rb").read())[24000:]; m = sum(x) / max(1, len(x))
print(round(20 * math.log10(max(1e-3, math.sqrt(sum((v - m) ** 2 for v in x) / max(1, len(x)))) / 32768)))')
    rm -f /run/mic.raw; printf ' %s %s dB' "$1" "$db"
    [ "$db" -gt -75 ] || { printf ' (SILENT)'; bad=1; }
}
ps -C q6voiced >/dev/null || { echo 'q6voiced is not running'; exit 2; }
for order in "earpiece speaker earpiece speaker earpiece" "speaker earpiece speaker" "earpiece earpiece speaker speaker earpiece"; do
    printf 'call:'; first=1
    for mode in $order; do $C "$mode"; [ -z "$first" ] || call 0 4; first=; sleep .3; level "$mode"; done
    call 4 7; $C off; echo
done
[ $bad = 0 ] && echo PASS || { echo FAIL; exit 1; }
