#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Run from the directory containing icebird.c and the pinned src/ snapshot.
set -eu
cc=${CC:-arm-linux-gnueabihf-gcc}
flags="-std=gnu11 -O2 -fno-strict-aliasing -Isrc ${CPUFLAGS--mcpu=cortex-a9}"
# TEST excludes host SWIs and snapshots. Remove their unused host includes.
sed -E '/^#include "(accelerators|keyboard|hostfs|hostclipboard|hostcmd|savestate|network)\.h"/d' src/arm_common.c > common.c
"$cc" $flags -DTEST -c common.c -o common.o
# Translated fetches return one word. Recheck permissions even within a page.
if grep -q ICEBIRD_WORD_FETCH icebird.c; then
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
