#!/usr/bin/env bash
# Runs a command as root of a private user namespace in which arm64 programs work. It needs no real
# root and changes nothing on the host. Debian's qemu-user-binfmt registers arm64 only through systemd,
# so on Devuan the host cannot run arm64 programs by itself.
set -euo pipefail
(($#)) || { echo "Usage: tools/in-arm64.sh COMMAND [ARGUMENT...]" >&2; exit 2; }
conf=/usr/lib/binfmt.d/qemu-aarch64.conf
[[ -r $conf ]] || { echo 'Missing: sudo apt install qemu-user-binfmt' >&2; exit 1; }
# shellcheck disable=SC2016
exec unshare --user --map-auto --map-root-user --mount --pid --fork --kill-child --ipc --uts --mount-proc \
    sh -ec 'mount -t binfmt_misc binfmt_misc /proc/sys/fs/binfmt_misc
            cat "$0" >/proc/sys/fs/binfmt_misc/register
            exec "$@"' "$conf" "$@"
