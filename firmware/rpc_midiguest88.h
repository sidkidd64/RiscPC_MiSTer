// SPDX-License-Identifier: GPL-2.0-only
#ifndef RPC_MIDIGUEST88_H
#define RPC_MIDIGUEST88_H

#include <stdint.h>

// Output-only bridge for direct calls to Acorn MIDI_TxCommand (&404CA).
// Acorn MIDI User Guide, pp. 32-33. DOOMSupport supplies a complete
// status and up to two data bytes in R0, with R1 = 0 for immediate output.
// There is no guest memory access, MIDI input, clock or scheduler here.
typedef struct {
    unsigned enabled;
    unsigned calls, sent, dropped, ignored, notes;
} rpc_midi_guest88;

typedef int (*rpc_midi_output88)(void *, const uint8_t *, unsigned);

// Caller has checked the ARM predicate and still owns the PC increment.
// On a miss, preserve the complete guest state and take the normal SWI.
static inline int rpc_midi_swi88(rpc_midi_guest88 *g, uint32_t op,
                                 uint32_t r[17], unsigned psr,
                                 rpc_midi_output88 output, void *opaque)
{
    if (!g->enabled || !output || (op & 0x0ffdffffu) != 0x0f0404cau ||
        (op >> 28) == 15 || (psr != 15 && psr != 16) ||
        r[1] || (r[0] >> 28)) return 0;

    uint8_t bytes[3] = { (uint8_t)r[0], (uint8_t)(r[0] >> 8),
                         (uint8_t)(r[0] >> 16) };
    unsigned status = bytes[0], kind = status >> 4;
    // FluidSynth's shell has no pressure command. Leave pressure, SysEx
    // and other system messages to RISC OS. FF is System Reset, which
    // DOOMSupport uses between pieces.
    if (kind == 10 || kind == 13 || (kind == 15 && status != 0xff)) return 0;
    unsigned n = status == 0xff ? 1 : (kind == 12 ? 2 : 3);
    ++g->calls;
    // For defined commands, bits 24-25 and unused data bytes are ignored.
    // The Acorn API silently ignores missing status or out-of-range data.
    if (status < 0x80 || (n >= 2 && bytes[1] >= 128) ||
        (n == 3 && bytes[2] >= 128)) {
        ++g->ignored;
    } else if (output(opaque, bytes, n)) {
        ++g->sent;
        if (kind == 9 && bytes[2]) ++g->notes;
    } else {
        // The host transport must never stall an interrupt-time sender.
        // Record congestion locally, do not retry an already submitted event.
        ++g->dropped;
    }

    // R15 is packed PC/PSR in 26-bit mode, R16 is CPSR in 32-bit mode.
    // Successful immediate calls preserve R0, R1, NZC and all register banks.
    r[psr] &= ~UINT32_C(0x10000000);
    return 1;
}

#endif
