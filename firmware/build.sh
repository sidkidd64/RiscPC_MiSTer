#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Run from the directory containing icebird.c and the pinned src/ snapshot.
set -eu
cc=${CC:-arm-linux-gnueabihf-gcc}
flags="-std=gnu11 -O2 -fno-strict-aliasing -Isrc ${CPUFLAGS--mcpu=cortex-a9}"
# The HDMI model's 1 KiB data cache in icebird.c checks AP and privilege.
# The upstream 4 KiB maps are permanently unused. Skip their extra host loads.
live=0
case " $flags " in
    *" -DICEBIRD_HDMI "*|*" -DICEBIRD_HDMI="*)
        live=1
        mkdir -p live
        sed -E 's/if \((vraddrl|vwaddrl)\[addr >> 12\] \& [13]\)/if (1)/' src/mem.h > live/mem.h
        test "$(grep -Fc 'if (1)' live/mem.h)" = 4
        flags="-Ilive $flags"
        ;;
esac
# TEST excludes host SWIs and snapshots. Remove their unused host includes.
sed -E '/^#include "(accelerators|keyboard|hostfs|hostclipboard|hostcmd|savestate|network)\.h"/d' src/arm_common.c > common.c
"$cc" $flags -DTEST -c common.c -o common.o
# Reuse the live backing pointer for the smallest SA-110 permission granule.
# Privilege changes, translation-table writes and CP15 invalidate pccache.
# getpccache(PC) either stops with the exact PC or returns its live word.
if [ "$live" = 1 ]; then
    sed -e 's/PC >> 12/PC >> 10/g' \
        -e 's/pccache2 = getpccache(PC);/pccache2 = getpccache(PC) - ((PC >> 2) \& 255u);/' \
        -e 's/opcode = pccache2\[PC >> 2\];/opcode = pccache2[(PC >> 2) \& 255u];/' src/arm.c > fetch.c
    grep -Fq 'if ((PC >> 10) != pccache)' fetch.c
    grep -Fq 'pccache = PC >> 10;' fetch.c
    grep -Fq 'pccache2 = getpccache(PC) - ((PC >> 2) & 255u);' fetch.c
    grep -Fq 'opcode = pccache2[(PC >> 2) & 255u];' fetch.c
    "$cc" $flags -c fetch.c -o arm.o
elif grep -q ICEBIRD_WORD_FETCH icebird.c; then
    sed -e 's/if ((PC >> 12) != pccache) {/\{/' \
        -e 's/opcode = pccache2\[PC >> 2\];/opcode = *pccache2;/' src/arm.c > fetch.c
    grep -Fq 'opcode = *pccache2;' fetch.c
    if grep -Fq 'if ((PC >> 12) != pccache)' fetch.c; then exit 1; fi
    "$cc" $flags -c fetch.c -o arm.o
else
    "$cc" $flags -c src/arm.c -o arm.o
fi
"$cc" $flags -Wall -Werror -c icebird.c -o icebird.o
"$cc" -static icebird.o arm.o common.o -o icebird
