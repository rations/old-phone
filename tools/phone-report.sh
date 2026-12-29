#!/usr/bin/env bash
# Reads information from a phone running Android. It changes nothing on the phone.
# The summary holds only the fields listed here. The full output, which can contain phone numbers and serial
# numbers, goes to private/, which Git ignores.
set -euo pipefail

usage() {
    cat <<'U'
Usage: tools/phone-report.sh [-s SERIAL] [--call]
  -s SERIAL  choose a phone when more than one is connected
  --call     run while a call is connected, with Wi-Fi off, to see which network carries it
U
}

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
serial='' mode=report
while (($#)); do
    case $1 in
        -s) [[ $# -ge 2 ]] || { usage >&2; exit 2; }; serial=$2; shift 2 ;;
        --call) mode=call; shift ;;
        -h|--help) usage; exit 0 ;;
        *) usage >&2; exit 2 ;;
    esac
done

command -v adb >/dev/null || { echo 'adb is missing. Install it: sudo apt install adb' >&2; exit 1; }

devices=$(adb devices | awk 'NR > 1 && NF >= 2 {print $1, $2}')
if [[ -z $serial ]]; then
    count=$(grep -c . <<<"$devices" || true)
    if ((count == 0)); then
        echo 'No phone found. Check the cable and that USB debugging is on.' >&2; exit 1
    elif ((count > 1)); then
        echo 'More than one phone is connected. Choose one with -s:' >&2; echo "$devices" >&2; exit 1
    fi
    serial=${devices%% *}
fi
state=$(awk -v s="$serial" '$1 == s {print $2}' <<<"$devices")
case $state in
    device) ;;
    unauthorized) echo 'Accept the USB debugging prompt on the phone, then run this again.' >&2; exit 1 ;;
    *) echo "Phone $serial is not ready (state: ${state:-not connected})." >&2; exit 1 ;;
esac

# stdin is closed so that adb cannot swallow this script's input.
sh_() { timeout 20 adb -s "$serial" shell "$@" </dev/null 2>/dev/null | tr -d '\r' || true; }
# With two SIM slots, some values are lists with an empty half.
prop() { sh_ getprop "$1" | sed 's/^,//; s/,$//'; }
show() { printf '%-22s %s\n' "$1" "${2:-unknown}"; }

device=$(prop ro.product.vendor.device)
[[ -n $device ]] || device=$(prop ro.product.device)
umask 077
mkdir -p "$root/private/reports"
raw=$root/private/reports/$(date +%Y%m%d-%H%M%S)-${device//[^A-Za-z0-9_-]/_}-$mode.txt

# Only the radio technology, registration and call state: no numbers, cell IDs or SIM identifiers.
radio() {
    grep -oE 'mCallState=[0-9]+|m(Voice|Data)RegState=[0-9]+\([A-Z_]+\)|getRil(Voice|Data)RadioTechnology=[0-9]+\([A-Za-z0-9_+-]+\)|mOperatorAlphaLong=[^,}]*' |
        sort | uniq -c | sed 's/^ *[0-9]* /  /'
}

if [[ $mode == call ]]; then
    echo "Phone: ${device:-unknown}. Checking the call for about 10 seconds."
    active=0
    for i in 1 2 3 4 5; do
        dump=$(sh_ dumpsys telephony.registry)
        printf '=== sample %s\n%s\n' "$i" "$dump" >>"$raw"
        # mCallState=2 also means dialling or ringing out. Foreground call state 1 means answered.
        grep -q 'Foreground call state: 1,' <<<"$dump" && active=$((active + 1))
        echo "Sample $i:"; radio <<<"$dump"
        ((i == 5)) || sleep 2
    done
    echo
    if ((active == 0)); then
        echo 'Result: no connected call was seen. Start a call, wait until it is answered, and run this again.'
        exit 1
    fi
    echo "Result: a call was connected in $active of 5 samples."
    wifi=$(sh_ settings get global wifi_on)
    show 'Wi-Fi setting' "${wifi:-unknown} (0 = off; it must be off for this test)"
    # Only samples taken during the call count, and only the voice radio of the slot in service.
    techs=$(awk '/^=== sample/{n++} {t[n] = t[n] "\n" $0} END {for (i = 1; i <= n; i++) if (t[i] ~ /Foreground call state: 1,/) print t[i]}' "$raw" |
        grep -oE 'getRilVoiceRadioTechnology=[0-9]+\([A-Za-z0-9_+-]+\)' | sed 's/.*(//; s/)//' | grep -v '^Unknown$' | sort -u | xargs)
    show 'Voice radio in call' "$techs"
    # The data link called "ims" carries VoLTE. WWAN is the mobile network, WLAN is Wi-Fi calling.
    ims=$(grep 'mPreciseDataConnectionState' "$raw" | sed 's/state: /\n&/g' | grep '^state: CONNECTED' | grep -E '\] ims' |
        grep -oE 'transport: [A-Z]+' | sed 's/.*: //' | sort -u | xargs)
    show 'VoLTE link' "$ims (WWAN = mobile network, WLAN = Wi-Fi)"
    if [[ $wifi == 0 && $ims == WWAN && -n $techs ]] && ! tr ' ' '\n' <<<"$techs" | grep -qvE '^(LTE|LTE_CA|NR|NR_SA)$'; then
        echo 'PASS: an answered call on LTE or NR, with Wi-Fi off and the VoLTE link on the mobile network.'
    else
        echo 'NOT PROVEN: Wi-Fi was on, the call left LTE or NR, or the VoLTE link was not on the mobile network.'
    fi
else
    {
        echo '=== getprop'; sh_ getprop
        for s in telephony.registry carrier_config battery display; do echo "=== $s"; sh_ dumpsys "$s"; done
        echo '=== partitions'; sh_ ls -l /dev/block/by-name
        echo '=== meminfo'; sh_ cat /proc/meminfo
        echo '=== modules'; sh_ cat /proc/modules
        echo '=== kernel'; sh_ uname -a
    } >"$raw"
    show 'Model' "$(prop ro.product.vendor.model)"
    show 'Codename' "$device"
    show 'Hardware SKU' "$(prop ro.boot.hardware.sku)"
    show 'Chip' "$(prop ro.board.platform)"
    show 'Android' "$(prop ro.build.version.release)"
    show 'Build' "$(prop ro.build.display.id)"
    show 'Security patch' "$(prop ro.build.version.security_patch)"
    show 'Software channel' "$(prop ro.carrier)"
    show 'Baseband' "$(prop gsm.version.baseband)"
    show 'Kernel' "$(sh_ uname -r)"
    show 'Current slot' "$(prop ro.boot.slot_suffix)"
    show 'Verified boot' "$(prop ro.boot.verifiedbootstate)"
    show 'Bootloader locked' "$(prop ro.boot.flash.locked) (1 = locked)"
    show 'SIM operator' "$(prop gsm.sim.operator.alpha)"
    show 'Network' "$(prop gsm.operator.alpha)"
    show 'Network type' "$(prop gsm.network.type)"
    show 'RAM' "$(sed -n 's/^MemTotal: *//p' "$raw" | head -n 1)"
    show 'Screen' "$(sh_ wm size | head -n 1)"
    # The stock kernel's build options, for the rescue system (docs/RESCUE.md). Not private.
    config=${raw%.txt}.kernel-config
    timeout 20 adb -s "$serial" exec-out cat /proc/config.gz </dev/null 2>/dev/null | gzip -dc >"$config" 2>/dev/null || true
    if [[ -s $config ]]; then
        echo 'Kernel options the rescue system needs (all should be =y):'
        for o in BLK_DEV_INITRD RD_GZIP BINFMT_SCRIPT TMPFS CONFIGFS_FS USB_CONFIGFS USB_CONFIGFS_ACM USB_DWC3_MSM MSM_QUSB_PHY SCSI_UFS_QCOM; do
            line=$(grep -E "^CONFIG_$o=" "$config" || echo "CONFIG_$o is not set")
            echo "  ${line#CONFIG_}"
        done
    else
        rm -f "$config"; echo 'Kernel options: this phone does not let adb read them.'
    fi
    echo 'Radio state:'; awk '/^=== /{p = ($2 == "telephony.registry")} p' "$raw" | radio
    echo 'VoLTE settings from the carrier profile:'
    grep -oE '(carrier_volte_available_bool|carrier_volte_provisioned_bool|editable_enhanced_4g_lte_bool|carrier_wfc_ims_available_bool) = (true|false)' "$raw" |
        sort -u | sed 's/^/  /' || echo '  not reported'
    case $device in
        cypfq) echo 'This is the Moto G51 5G, the target phone.' ;;
        *) echo "Note: the target phone's codename is cypfq, and this one is '${device:-unknown}'." ;;
    esac
fi
echo
echo "Full output (private, do not share): $raw"
