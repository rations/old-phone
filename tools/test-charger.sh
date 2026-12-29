#!/usr/bin/env bash
# Runs the charger driver from kernel/patches/0005 on this computer with a pretend chip: limits, temperatures, faults,
# battery percentage. It takes a second. It cannot show that the real chip obeys; that needs the phone.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
awk '/^\+\+\+ /{on = /pm7250b_charger\.c$/; next} /^--- |^@@/{next} on && /^\+/{print substr($0, 2)}' \
    "$root/kernel/patches/0005-pm7250b-battery-and-charger.patch" | grep -v '^#include <linux/' >"$work/driver.c"
cp "$root"/tools/charger-test/{shim.h,test.c} "$work/"
curve=$(sed -n '/ocv-capacity-table-0/,/;/p' "$root/kernel/dts/sm4350-motorola-cypfq.dts" | grep -oE '<[0-9]+ [0-9]+>' | sed -E 's/<([0-9]+) ([0-9]+)>/{\1,\2}/' | paste -sd,)
gcc -std=gnu11 -Wall -Wno-unused -Wno-format -fsanitize=address,undefined -fno-sanitize=shift -DCURVE="$curve" -o "$work/t" "$work/test.c"
"$work/t"
