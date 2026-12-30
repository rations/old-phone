#!/bin/sh
# Runs on the phone, as root, with the desktop on the screen and nothing else in use: does Pivuan Camera take photos and videos, and is
# the camera off whenever it should be? It makes a few pictures of whatever is in front of the phone, and removes them again.
#   for f in test-camera.sh pretend-touch.py; do tools/devuan-shell.py --put tools/$f /run/$f; done; tools/devuan-shell.py 'sh /run/test-camera.sh'
card=/proc/asound/MotorolaG51 light='/sys/class/leds/white:torch/brightness' bad=0 home=$(getent passwd phone | cut -d: -f6)
touch() { python3 /run/pretend-touch.py "$@"; }
owner() {   # as the owner, in the desktop
    tr '\0' '\n' <"/proc/$(pidof -s jwm)/environ" | grep -E '^(DISPLAY|XAUTHORITY|DBUS_SESSION_BUS_ADDRESS|XDG_[A-Z_]*|HOME|PATH|GDK_DPI_SCALE|LANG)=' | sed "s/=\(.*\)/='\1'/; s/^/export /" >/run/owner.env
    chmod 644 /run/owner.env; su phone -s /bin/sh -c ". /run/owner.env; cd; $1"
}
start() { owner 'setsid pivuan-camera >/dev/null 2>&1 </dev/null &'; sleep 4; }
end() { pkill -x pivuan-camera; sleep 2; }
sensor() { cat /sys/bus/i2c/devices/*-0056/power/runtime_status; }
front() { cat /sys/bus/i2c/devices/*-0010/power/runtime_status; }
mic() { head -n 1 $card/pcm1c/sub0/status; }
new() { find "$home/$1" -name "$2" -newer /run/camera-test -size +20k 2>/dev/null; }
check() { if eval "$2"; then echo "ok    $1"; else echo "FAIL  $1"; bad=1; fi; }
clean() { new Pictures 'IMG_*.jpg' | xargs -r rm -f; new Videos 'VID_*.mp4' | xargs -r rm -f; }
trap 'end; echo 0 >"$light"; clean; rm -f /run/owner.env /run/camera-test' EXIT
: >/run/camera-test; sleep 1; end; touch wake
start
check 'the window opens and the camera runs'      '[ "$(sensor)" = active ]'
touch 540,2190; sleep 6
check 'a photo is saved'                          '[ "$(new Pictures "IMG_*.jpg" | wc -l)" = 1 ]'
check 'the preview is back'                       '[ "$(sensor)" = active ]'
touch 950,2190; sleep 4
check 'the front camera instead of the other'     '[ "$(front)/$(sensor)" = active/suspended ]'
touch 940,170 540,2190; sleep 7
check 'a photo with it, and no light to the back' '[ "$(cat "$light")/$(new Pictures "IMG_*.jpg" | wc -l)" = 0/2 ]'
touch 950,2190; sleep 4
check 'back again'                                '[ "$(front)/$(sensor)" = suspended/active ]'
touch 360,170; sleep 3; touch 540,2190; sleep 4
check 'a video records with sound'                'mic | grep -q RUNNING'
owner '/usr/lib/old-phone/programs-sound off'
check 'a call gets the microphone at once'        'mic | grep -q closed'
sleep 1; check 'the video is saved'               '[ "$(new Videos "VID_*.mp4" | wc -l)" = 1 ]'
touch 540,2190; sleep 2
check 'no recording during a call'                'mic | grep -q closed && [ "$(new Videos "VID_*.mp4" | wc -l)" = 1 ]'
owner '/usr/lib/old-phone/programs-sound on'; sleep 1
touch 940,170; sleep 1; check 'the light goes on' '[ "$(cat "$light")" -gt 0 ]'
touch 540,2190; sleep 3; touch power; sleep 2
check 'dark screen: video saved, all off'         '[ "$(sensor)/$(front)/$(cat "$light")" = suspended/suspended/0 ] && mic | grep -q closed && [ "$(new Videos "VID_*.mp4" | wc -l)" = 2 ]'
touch wake; sleep 3
check 'lit again: the camera, not the light'      '[ "$(sensor)/$(cat "$light")" = active/0 ]'
owner 'setsid lxterminal >/dev/null 2>&1 &'; sleep 5
check 'behind another program: off'               '[ "$(sensor)" = suspended ]'
pkill -x lxterminal; sleep 3
check 'in front again: on'                        '[ "$(sensor)" = active ]'
touch 820,50; sleep 3
check 'put away: off'                             '[ "$(sensor)" = suspended ]'
start; touch 180,170; sleep 3; n=$(new Pictures 'IMG_*.jpg' | wc -l); touch 540,2190 1020,50; sleep 8
check 'closed at once: the photo is saved'        '[ "$(new Pictures "IMG_*.jpg" | wc -l)" = $((n + 1)) ] && ! pgrep -x pivuan-camera'
start; touch 940,170 940,170; pkill -KILL -x pivuan-camera; sleep 1
check 'after a crash the light goes off'          '[ "$(cat "$light")" = 0 ]'
[ $bad = 0 ] && echo PASS || { echo FAIL; exit 1; }
