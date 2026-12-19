#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Run from the directory containing icebird.c and the pinned src/ snapshot.
set -eu
cc=${CC:-arm-linux-gnueabihf-gcc}
flags="-std=gnu11 -O2 -fno-strict-aliasing -Isrc ${CPUFLAGS--mcpu=cortex-a9}"
# TEST excludes host SWIs and snapshots. Remove their unused host includes.
sed -E '/^#include "(accelerators|keyboard|hostfs|hostclipboard|hostcmd|savestate|network)\.h"/d' src/arm_common.c > common.c
"$cc" $flags -DTEST -c common.c -o common.o
"$cc" $flags -c src/arm.c -o arm.o
"$cc" $flags -Wall -Werror -c icebird.c -o icebird.o
"$cc" -static icebird.o arm.o common.o -o icebird
