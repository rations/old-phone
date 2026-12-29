#!/usr/bin/env bash
# Saves a picture of the phone's screen, as Devuan shows it, half size:  tools/phone-picture.sh FILE.png
# It can show private texts and numbers: keep the file in private/ or a scratch folder.
set -euo pipefail
sh=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)/devuan-shell.py
"$sh" 'cat >/root/shot.py <<<"import gi; gi.require_version(\"Gdk\",\"3.0\"); from gi.repository import Gdk; w=Gdk.get_default_root_window(); p=Gdk.pixbuf_get_from_window(w,0,0,w.get_width(),w.get_height()); p.scale_simple(540,1230,2).savev(\"/run/shot.png\",\"png\",[],[])"; XAUTHORITY=$(ls -t /tmp/serverauth.* | head -1) DISPLAY=:0 python3 /root/shot.py; echo BEGIN; base64 -w 1000 /run/shot.png; echo END; rm -f /run/shot.png' |
    tr -d '\r' | sed -n '/^BEGIN$/,/^END$/p' | sed '1d;$d' | base64 -d >"$1"
