#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# RiscPC v0.0.48. Give the editors their own writable :4. Do not select
# or fall back to the user's normal boot volume.
set -eu
dir=/media/fat/games/RiscPC
disk=$dir/Editors.hdf
rom=$dir/RISCOS.ROM
if [ "$#" -gt 1 ]; then
    echo 'Usage: sh /media/fat/Editors.sh [--check-ide | Demos.hdf]' >&2
    exit 1
fi
if [ ! -f "$disk" ] || [ -L "$disk" ] ||
   [ "$(dd if="$disk" bs=1 skip=3542 count=10 2>/dev/null)" != 'Editors   ' ]; then
    echo 'Expected a separate Editors.hdf. Run RiscPC-Editors.cmd on Windows first.' >&2
    exit 1
fi
demo=
case "${1-}" in
    --check-ide|'') ;;
    -*|*/*) echo 'Use a demo filename in games/RiscPC.' >&2; exit 1 ;;
    *) demo=$dir/$1 ;;
esac
tmp=$(mktemp -d /tmp/rpc-edit.XXXXXX)
bin=$tmp/riscpc
trap 'rm -f "$bin"; rmdir "$tmp"' EXIT
cp /media/fat/riscpc-desktop "$bin"
chmod +x "$bin"
"$bin" --check-ide "$disk" ${demo:+"$demo"}
if [ "${1-}" = --check-ide ]; then exit 0; fi
if [ ! -f "$rom" ]; then echo "Missing $rom" >&2; exit 1; fi
set -- --hd4 "$disk"
if [ -n "$demo" ]; then set -- "$@" --hd5 "$demo"; fi
"$bin" "$@" "$rom"
