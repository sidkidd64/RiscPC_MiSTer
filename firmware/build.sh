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
        # This is a fixed-address static executable. Avoid GOT lookups in
        # the CPU dispatcher even when the toolchain defaults to PIE.
        flags="-fno-pie -Ilive $flags"
        ;;
esac
# TEST excludes host SWIs and snapshots. Remove their unused host includes.
sed -E '/^#include "(accelerators|keyboard|hostfs|hostclipboard|hostcmd|savestate|network)\.h"/d' src/arm_common.c > common.c
if [ "$live" = 1 ]; then
    # Keep upstream multi-register operations as the independent oracle.
    sed -E -i -e '/^#include "mem.h"/a #include "rpc_cpu.h"' \
        -e '/^arm_(load|store)_multiple(_s)?\(/ {n; a\    if (!rpc_batch.reference && rpc_multiple(opcode, address, writeback)) return;
        }' common.c
    test "$(grep -Fc 'if (!rpc_batch.reference && rpc_multiple(' common.c)" = 4
fi
"$cc" $flags -DTEST -c common.c -o common.o
# Reuse the live backing pointer for the smallest SA-110 permission granule.
# Privilege changes, translation-table writes and CP15 invalidate pccache.
# getpccache(PC) either stops with the exact PC or returns its live word.
if [ "$live" = 1 ]; then
    # ARM610/710 use upstream ARMv3 instruction dispatch. Keep the upstream
    # condition table for all predicates except AL (always). The inline
    # hook knows the exact batch size, so fail closed on an upstream change.
    grep -Fq 'for (linecyc = 0; linecyc < 200; linecyc++)' src/arm.c
    # SMLAL(S) multiplies signed 32-bit operands, but shifts the upper
    # accumulator word and adds the product modulo 2^64. Keep the product
    # signed and use unsigned arithmetic for assembly and wraparound.
    sed -e '/^#include "arm_common.h"/a #include "rpc_cpu.h"\n#include "rpc_banks.h"' \
        -e '/debugger_exception_hook(mmode, address, arm.reg\[15\]);/a\        if (rpc_enter_exception(mmode,address,diff)) return;' \
        -e '/uint32_t c, om = arm.mode;/a\        if (rpc_swap_banks(om,m)) goto rpc_psr;' \
        -e '/^void updatemode_at(/,/^}/s/^        if (ARM_MODE_32(arm.mode)) {/rpc_psr: if (ARM_MODE_32(arm.mode)) {/' \
        -e '/^static const uint32_t \*pccache2;/a #include "rpc_burst47.h"\n#include "rpc_native.h"\n#include "rpc_burst.h"' \
        -e '/for (linecyc = 0; linecyc < 200; linecyc++) {/i\    if (!rpc_batch.reference && !rpc_batch.old_burst && !rpc_batch.no_native && !rpc_batch.trace && !arm.event && rpc_devices_idle()) rpc_batch.boundary = 200;' \
        -e '/for (linecyc = 0; linecyc < 200; linecyc++) {/a\        if (!rpc_batch.reference && (unsigned)linecyc < rpc_batch.boundary) { linecyc = rpc_execute(linecyc); if (linecyc == 200) break; }' \
        -e '/if (debugger_hook_active && debugger_instruction_hook(PC, opcode)) {/,/}/c\        rpc_instruction(PC, opcode, linecyc);' \
        -e '/if (debugger_hook_active) {/,/}/d' \
        -e '/inscount += 200;/a\    rpc_batch_end();' \
        -e 's/if (flaglookup/if ((opcode >> 28) == 14u || flaglookup/' \
        -e 's/if (arm.arch_v4) {/if (__builtin_expect(arm.arch_v4, 1)) {/' \
        -e 's/mem_read/rpc_read/g; s/mem_write/rpc_write/g' \
        -e 's/^\([[:space:]]*\)int64_t current = ((int64_t) arm\.reg\[MULRD\] << 32)/\1uint64_t current = ((uint64_t) arm.reg[MULRD] << 32)/' \
        -e 's/^\([[:space:]]*\)int64_t mulres = (mula \* mulb) + current;/\1uint64_t mulres = (uint64_t)(mula * mulb) + current;/' \
        -e 's/PC >> 12/PC >> 10/g' \
        -e 's/pccache2 = getpccache(PC);/pccache2 = rpc_fetch_page(PC);/' \
        -e 's/opcode = pccache2\[PC >> 2\];/opcode = pccache2[(PC >> 2) \& 255u];/' src/arm.c > fetch.c
    grep -Fq 'if (__builtin_expect(arm.arch_v4, 1)) {' fetch.c
    test "$(grep -Fc 'rpc_enter_exception(mmode,address,diff)' fetch.c)" = 1
    test "$(grep -c '^rpc_psr:' fetch.c)" = 1
    test "$(grep -Fc 'rpc_swap_banks(om,m)' fetch.c)" = 1
    grep -Fq 'rpc_instruction(PC, opcode, linecyc);' fetch.c
    grep -Fq 'linecyc = rpc_execute(linecyc);' fetch.c
    grep -Fq 'rpc_devices_idle()) rpc_batch.boundary = 200;' fetch.c
    grep -Fq 'rpc_batch_end();' fetch.c
    test "$(grep -Ec 'rpc_(read|write)(8|32)\(' fetch.c)" = 8
    test "$(grep -Fc 'uint64_t current = ((uint64_t) arm.reg[MULRD] << 32)' fetch.c)" = 4
    test "$(grep -Fc 'uint64_t mulres = (uint64_t)(mula * mulb) + current;' fetch.c)" = 2
    grep -Fq 'if ((PC >> 10) != pccache)' fetch.c
    grep -Fq 'pccache = PC >> 10;' fetch.c
    grep -Fq 'pccache2 = rpc_fetch_page(PC);' fetch.c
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
"$cc" $flags -static icebird.o arm.o common.o -o icebird
