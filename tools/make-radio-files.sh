#!/usr/bin/env bash
# Packs what the modem needs into private/radio-files.tar.gz, from the backup of this phone in private/backups:
#   its firmware and that of the audio, compute and graphics processors (from modem_b and the vendor image), copies of its
#   settings (modemst1, modemst2, fsg, fsc) and its SIM-lock files (persist)
# Slot b is the one this phone runs from (docs/HARDWARE.md). It only reads the backups. The result holds the phone's IMEI and radio calibration: never publish it.
set -euo pipefail
export PATH=$PATH:/usr/sbin LC_ALL=C
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
backup=$(ls -d "$root"/private/backups/cypfq-* | tail -n 1)
umask 077
work=$(mktemp -d "$root/private/radio.XXXXXX"); trap 'rm -rf "$work"' EXIT
(cd "$backup" && grep -E ' \*?(\./)?(sdf\.modem_b|sde\.persist|sde\.modemst1|sde\.modemst2|sde\.fsc|sdf\.fsg_b)\.img$' SHA256SUMS | sha256sum --quiet -c -) ||
    { echo 'A backup file is damaged.' >&2; exit 1; }
fw=$work/t/lib/firmware/qcom/sm4350/motorola/cypfq radio=$work/t/var/lib/old-phone/radio
mkdir -p "$fw" "$radio/efs" "$radio/mpss" "$work/image" "$work/persist"
debugfs -R "rdump /image $work/image" "$backup/sdf.modem_b.img" 2>/dev/null
debugfs -R "rdump /rfs/msm/mpss $work/persist" "$backup/sde.persist.img" 2>/dev/null
i=$work/image/image
cp -r "$i"/{modem.*,adsp.*,cdsp.*,adsp*.jsn,cdsp*.jsn,ipa_fws.*,modem_pr,mannar,modemr.jsn,modemuw.jsn,wlanmdsp.mbn} "$fw/"
# The Wi-Fi calibration for this model, under the name that ath10k looks for.
mkdir -p "$work/t/lib/firmware/ath10k/WCN3990/hw1.0"
cp "$i/bdwlan_cypfq_ipa.bin" "$work/t/lib/firmware/ath10k/WCN3990/hw1.0/board.bin"
# The speaker amplifier's settings, from the stock vendor image.
debugfs -R "dump /firmware/aw882xx_pid_2113_acf.bin $fw/aw88261_acf.bin" "$root/private/firmware/vendor-files/vendor.img" 2>/dev/null
[[ $(stat -c %s "$fw/aw88261_acf.bin") == 1036 ]] || { echo 'The amplifier settings are missing.' >&2; exit 1; }
# The graphics chip's, from the vendor image, and the signed part that takes it out of its protected mode, from modem_b.
gpu=$work/t/lib/firmware/qcom
for f in a630_sqe.fw a619_gmu.bin; do debugfs -R "dump /firmware/$f $gpu/$f" "$root/private/firmware/vendor-files/vendor.img" 2>/dev/null; done
[[ $(stat -c %s "$gpu/a630_sqe.fw") == 32456 && $(stat -c %s "$gpu/a619_gmu.bin") == 32768 ]] || { echo 'The graphics firmware is missing.' >&2; exit 1; }
cp "$i"/a615_zap.{mdt,b00,b01,b02} "$gpu/"
cp -r "$work/persist/mpss/." "$radio/mpss/"
cp "$backup/sde.modemst1.img" "$radio/efs/modem_fs1"
cp "$backup/sde.modemst2.img" "$radio/efs/modem_fs2"
cp "$backup/sdf.fsg_b.img" "$radio/efs/modem_fsg"
cp "$backup/sde.fsc.img" "$radio/efs/modem_fsc"
# What Motorola's kernel tells the modem about the phone. The modem needs it before its radio starts.
"$root/tools/make-unit-info.py"
cp "$root/private/radio/unit-info.bin" "$radio/"
# Every part that the .mdt files list has to be there.
python3 -I - "$fw"/{modem,adsp,cdsp}.mdt <<'P'
import os,struct,sys
bad=0
for p in sys.argv[1:]:
    d=open(p,'rb').read(); n=struct.unpack_from('<H',d,44)[0]; off=struct.unpack_from('<I',d,28)[0]
    assert d[4]==1, 'not a 32-bit ELF file'
    for i in range(n):
        size=struct.unpack_from('<I',d,off+32*i+16)[0]
        f='%s.b%02d'%(p[:-4],i)
        if size and (not os.path.exists(f) or os.path.getsize(f)!=size): bad+=1; print('missing or wrong size:',os.path.basename(f))
    print(os.path.basename(p),n,'parts')
print(bad,'bad'); sys.exit(bool(bad))
P
chmod -R u=rwX,go=rX "$work/t/lib"; chmod 755 "$work/t" "$work/t/var" "$work/t/var/lib" "$work/t/var/lib/old-phone"
tar --owner=0 --group=0 --sort=name -C "$work/t" -cf - lib var/lib/old-phone/radio | { command -v pigz >/dev/null && pigz || gzip -6; } >"$root/private/radio-files.tar.gz"
ls -l "$root/private/radio-files.tar.gz"
