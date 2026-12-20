// SPDX-License-Identifier: GPL-2.0-only
// MiSTer hps_io events to the Risc PC's PS/2 port and quadrature counters.
// Include after position[]. Only the interpreter thread accesses this state.
enum { RPC_KEYS = 128, RPC_BUTTON_EDGES = 16, RPC_CODES = 512 };
static struct {
    uint16_t keys[RPC_KEYS];
    unsigned first, count;
    uint8_t held[RPC_CODES], bytes[8];
    unsigned release_next, index, length;
    uint8_t buttons, edges[RPC_BUTTON_EDGES];
    unsigned edge, nedge;
} rpc_hid;

static void rpc_input_reset(void)
{
    // Guest reset discards the keyboard protocol state. The IOMD counters
    // are separate registers controlled by the guest.
    memset(&rpc_hid,0,sizeof rpc_hid);
    rpc_hid.release_next = RPC_CODES;
}

static void rpc_release_all(void)
{
    // Finish any partially transmitted sequence, then break only keys
    // already presented to the guest. Discard unsent events on focus loss.
    rpc_hid.first = rpc_hid.count = 0;
    rpc_hid.release_next = 0;
    rpc_hid.buttons = 0;
    rpc_hid.edge = rpc_hid.nedge = 0;
}

static int rpc_delta(unsigned byte, unsigned negative, unsigned overflow)
{
    if (overflow) return negative ? -255 : 255;
    return (int)(byte & 255) - (negative ? 256 : 0);
}

static void rpc_input_event(uint32_t value)
{
    switch (value >> 24) {
    case 1: { // hps_io key[9:0] = pressed, extended, scan code
        unsigned code = value & 255;
        if (!code || code == 0xff || code == 0x07) return; // F12 belongs to MiSTer
        if (rpc_hid.count == RPC_KEYS) {
            rpc_release_all();
            return;
        }
        unsigned tail = (rpc_hid.first + rpc_hid.count) % RPC_KEYS;
        rpc_hid.keys[tail] = value & 0x3ff;
        ++rpc_hid.count;
        break;
    }
    case 2: { // PS/2 sign bits are in the first byte. Main already negates Y.
        int dx = rpc_delta(value >> 8, value & 0x10, value & 0x40);
        int dy = rpc_delta(value >> 16, value & 0x20, value & 0x80);
        position[0] = (uint16_t)(position[0] + dx);
        position[1] = (uint16_t)(position[1] + dy);
        // Keep a short click visible even if both edges came in one batch.
        unsigned buttons = value & 7;
        if (buttons == rpc_hid.buttons) break;
        if (rpc_hid.nedge == RPC_BUTTON_EDGES) {
            rpc_hid.nedge = 0;
            rpc_hid.buttons = 0;
            break;
        }
        unsigned tail = (rpc_hid.edge + rpc_hid.nedge) % RPC_BUTTON_EDGES;
        rpc_hid.edges[tail] = rpc_hid.buttons = buttons;
        ++rpc_hid.nedge;
        break;
    }
    case 3: rpc_release_all(); break;
    }
}

static uint8_t rpc_buttons(void)
{
    unsigned b = rpc_hid.buttons;
    if (rpc_hid.nedge) {
        b = rpc_hid.edges[rpc_hid.edge];
        rpc_hid.edge = (rpc_hid.edge + 1) % RPC_BUTTON_EDGES;
        --rpc_hid.nedge;
    }
    // PS/2 left/right/middle -> active-low Select/Adjust/Menu.
    return 0x70 ^ ((b & 1) << 6) ^ ((b & 2) << 3) ^ ((b & 4) << 3);
}

// A complete make or break is encoded before its first byte is emitted.
// A held key is tracked from this point, even when focus changes mid-prefix.
static int rpc_key_pop(uint8_t *out)
{
    while (rpc_hid.index == rpc_hid.length) {
        while (rpc_hid.release_next < RPC_CODES && !rpc_hid.held[rpc_hid.release_next])
            ++rpc_hid.release_next;
        unsigned event;
        if (rpc_hid.release_next < RPC_CODES) {
            event = rpc_hid.release_next++;
        } else {
            if (!rpc_hid.count) return 0;
            event = rpc_hid.keys[rpc_hid.first];
            rpc_hid.first = (rpc_hid.first + 1) % RPC_KEYS;
            --rpc_hid.count;
        }
        unsigned key = event & 0x1ff, down = event >> 9;
        if (rpc_hid.held[key] == down) continue;
        rpc_hid.index = rpc_hid.length = 0;
        if (key == 0x177) { // Pause has no break.
            static const uint8_t pause[] = {0xe1,0x14,0x77,0xe1,0xf0,0x14,0xf0,0x77};
            memcpy(rpc_hid.bytes,pause,sizeof pause);
            rpc_hid.length = sizeof pause;
        } else if (key == 0x17c) { // Print Screen
            static const uint8_t make[] = {0xe0,0x12,0xe0,0x7c};
            static const uint8_t release[] = {0xe0,0xf0,0x7c,0xe0,0xf0,0x12};
            rpc_hid.length = down ? sizeof make : sizeof release;
            memcpy(rpc_hid.bytes,down ? make : release,rpc_hid.length);
        } else {
            if (key & 0x100) rpc_hid.bytes[rpc_hid.length++] = 0xe0;
            if (!down) rpc_hid.bytes[rpc_hid.length++] = 0xf0;
            rpc_hid.bytes[rpc_hid.length++] = (uint8_t)key;
        }
        if (key != 0x177) rpc_hid.held[key] = down;
    }
    *out = rpc_hid.bytes[rpc_hid.index++];
    return 1;
}

static int rpc_input_selftest(void)
{
    static const uint8_t chord[] = {0x12,0x1c,0xf0,0x1c,0xe0,0x75};
    static const uint8_t released[] = {0xf0,0x12,0xe0,0xf0,0x75};
    static const uint8_t special[] = {0xe1,0x14,0x77,0xe1,0xf0,0x14,0xf0,0x77,
                                      0xe0,0x12,0xe0,0x7c,0xe0,0xf0,0x7c,0xe0,0xf0,0x12};
    uint16_t x = position[0], y = position[1];
    uint8_t b;
    int failed = 1;
    rpc_input_reset();
    position[0] = 0xffff; position[1] = 1;
    rpc_input_event(0x02fe0229); // +2, -2, Select
    rpc_input_event(0x02000008);
    if (position[0] != 1 || position[1] != 0xffff ||
        rpc_buttons() != 0x30 || rpc_buttons() != 0x70) goto done;
    rpc_input_event(0x020100da); // negative X overflow, positive Y overflow, Adjust
    if (position[0] != 0xff02 || position[1] != 254 || rpc_buttons() != 0x60) goto done;
    rpc_input_event(0x0200000c);
    if (rpc_buttons() != 0x50) goto done;
    rpc_input_event(0x01000207); // reserved F12
    rpc_input_event(0x01000212); rpc_input_event(0x0100021c);
    rpc_input_event(0x0100001c); rpc_input_event(0x01000375);
    for (unsigned i=0; i<sizeof chord; ++i) {
        if (!rpc_key_pop(&b) || b != chord[i]) goto done;
        if (i == 4) rpc_input_event(0x03000000); // after E0
    }
    for (unsigned i=0; i<sizeof released; ++i)
        if (!rpc_key_pop(&b) || b != released[i]) goto done;
    if (rpc_buttons() != 0x70 || rpc_key_pop(&b)) goto done;
    rpc_input_event(0x01000377); rpc_input_event(0x0100037c); rpc_input_event(0x0100017c);
    for (unsigned i=0; i<sizeof special; ++i)
        if (!rpc_key_pop(&b) || b != special[i]) goto done;
    rpc_input_event(0x01000214);
    if (!rpc_key_pop(&b) || b != 0x14) goto done;
    for (unsigned i=0; i<=RPC_KEYS; ++i) rpc_input_event(0x0100021c);
    if (!rpc_key_pop(&b) || b != 0xf0 || !rpc_key_pop(&b) || b != 0x14 ||
        rpc_key_pop(&b)) goto done;
    failed = 0;
done:
    position[0] = x; position[1] = y;
    rpc_input_reset();
    return failed;
}
