// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "rpc_midiguest88.h"

static int capture(void *opaque, const uint8_t *bytes, unsigned count)
{
    unsigned *state = opaque;
    ++state[0];
    assert(count >= 1 && count <= 3);
    state[1] = count;
    state[2] = 0;
    for (unsigned i = 0; i < count; ++i)
        state[2] |= (unsigned)bytes[i] << (8 * i);
    return !state[3];
}

static void check(unsigned psr, unsigned op)
{
    rpc_midi_guest88 g = {0};
    unsigned state[4] = {0};
    uint32_t r[17], before[17];
    for (unsigned i = 0; i < 17; ++i) r[i] = 0xf000abcd + i * 4;
    r[0] = 0x006e07b2;
    r[1] = 0;
    memcpy(before, r, sizeof r);
    assert(!rpc_midi_swi88(&g, op, r, psr, capture, state));
    g.enabled = 1;
    assert(!rpc_midi_swi88(&g, op, r, psr, NULL, state));
    assert(!rpc_midi_swi88(&g, op, r, 14, capture, state));
    assert(!rpc_midi_swi88(&g, op, r, 17, capture, state));
    const uint32_t other[] = {0xef0604c9, 0xef0604cb, 0xef0604c0, 0xef02006f,
                              0xef1604ca, 0xff0604ca, 0xee0604ca};
    for (unsigned i = 0; i < sizeof other / sizeof *other; ++i)
        assert(!rpc_midi_swi88(&g, other[i], r, psr, capture, state));
    r[1] = 1;
    assert(!rpc_midi_swi88(&g, op, r, psr, capture, state) && r[1] == 1);
    r[1] = 0;
    r[0] |= 0x10000000;
    assert(!rpc_midi_swi88(&g, op, r, psr, capture, state) && r[0] == 0x106e07b2);
    r[0] = 0xf0;
    assert(!rpc_midi_swi88(&g, op, r, psr, capture, state) && r[0] == 0xf0);
    r[0] = before[0];
    assert(!g.calls && !state[0] && !memcmp(r, before, sizeof r));

    // Encode every channel voice status. Junk in unused bytes and the
    // optional length nibble must not extend or shorten a known command.
    for (unsigned s = 0x80; s < 0xf0; ++s) {
        unsigned short_form = s >= 0xc0 && s < 0xd0;
        r[0] = (short_form ? 0x03ff0700u : 0x016e0700u) | s;
        r[psr] |= 0x10000000;
        memcpy(before, r, sizeof r);
        if ((s >> 4) == 10 || (s >> 4) == 13) {
            assert(!rpc_midi_swi88(&g, op, r, psr, capture, state));
            assert(!memcmp(r, before, sizeof r));
            continue;
        }
        assert(rpc_midi_swi88(&g, op, r, psr, capture, state));
        before[psr] &= ~0x10000000u;
        assert(!memcmp(r, before, sizeof r));
        assert(state[1] == (short_form ? 2 : 3));
        assert(state[2] == (r[0] & (short_form ? 65535 : 0xffffff)));
    }
    assert(g.sent == 80 && g.notes == 16);
    r[0] = 0x00000790; // velocity zero
    assert(rpc_midi_swi88(&g, op, r, psr, capture, state) && g.notes == 16);
    r[0] = 0x00ffffff;
    assert(rpc_midi_swi88(&g, op, r, psr, capture, state));
    assert(state[1] == 1 && state[2] == 0xff);
    const uint32_t invalid[] = {0x7f, 0x0080c0, 0x805eb0, 0x0080e0};
    for (unsigned i = 0; i < sizeof invalid / sizeof *invalid; ++i) {
        r[0] = invalid[i];
        assert(rpc_midi_swi88(&g, op, r, psr, capture, state));
    }
    assert(g.ignored == 4 && state[0] == 82);
    state[3] = 1;
    r[0] = 0x007bb0;
    assert(rpc_midi_swi88(&g, op, r, psr, capture, state));
    assert(g.dropped == 1 && state[0] == 83 && g.sent == 82);
    assert(g.calls == g.sent + g.ignored + g.dropped);
}

int main(void)
{
    for (unsigned psr = 15; psr <= 16; ++psr) {
        check(psr, 0xef0404ca);
        check(psr, 0xef0604ca);
        check(psr, 0x3f0604ca);
    }
    puts("PASS: MIDI88 TxCommand direct/X, 26/32, all voice statuses, reset, invalid data, backpressure");
    return 0;
}
