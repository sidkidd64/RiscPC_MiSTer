#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
dir=/media/fat/games/RiscPC
echo "RiscPC 256 MiB + 2 MiB. Test ohne ROM und Festplatte."
log=$(mktemp "$dir/.ramtest.XXXXXX")
trap 'rm -f "$log"' EXIT
rc=0
sh /media/fat/RiscPC.sh --ram-test >"$log" 2>&1 || rc=$?
cat "$log"
mv -f "$log" "$dir/RAMtest.log"
sleep 10
exit "$rc"
