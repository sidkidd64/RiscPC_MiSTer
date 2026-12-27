// SPDX-License-Identifier: GPL-2.0-only
// MiSTer hps_io events to the Risc PC's PS/2 port and quadrature counters.
// Include after position[]. Only the interpreter thread accesses this state.
enum { RPC_KEYS = 128, RPC_BUTTON_EDGES = 16, RPC_CODES = 512 };
static int rpc_uk; // Pass raw UK set-2 events through when e.g. IntKey is loaded.
static struct {
    uint16_t keys[RPC_KEYS];
    unsigned first, count;
    // held: 1 = a guest key down, 2 = consumed locally (no break needed).
    uint8_t held[RPC_CODES], bytes[40];
    uint8_t command, leds, accent;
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

// Guest PS/2 command ED followed by a mask. The driver owns the LEDs,
// including any changes made via software and initial state at boot.
static void rpc_key_command(uint8_t value)
{
    if (value == 0xff) {
        rpc_input_reset();
    } else if (rpc_hid.command) {
        if (rpc_hid.command == 0xed && value < 8) rpc_hid.leds = value;
        rpc_hid.command = 0;
    } else if (value == 0xed || value == 0xf3 || value == 0xf0) {
        rpc_hid.command = value;
    }
}

static unsigned rpc_key_leds(void)
{
    // PS/2 low to high: Scroll, Num, Caps. MiSTer: Caps, Num, Scroll.
    unsigned mask = rpc_hid.leds;
    return (mask >> 2) | (mask & 2) | ((mask & 1) << 2);
}

static void rpc_release_all(void)
{
    // Finish any partially transmitted sequence, then break only keys
    // already presented to the guest. Discard unsent events on focus loss.
    rpc_hid.first = rpc_hid.count = 0;
    rpc_hid.release_next = 0;
    rpc_hid.accent = 0;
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
        // hps_io requests Win+F12 for the OSD. Main consumes that chord,
        // so an ordinary F12 (set 2 code 07) is a guest key like F1-F11.
        if (!code || code == 0xff) return;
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

static void rpc_scan(unsigned key, int down)
{
    if (key & 0x100) rpc_hid.bytes[rpc_hid.length++] = 0xe0;
    if (!down) rpc_hid.bytes[rpc_hid.length++] = 0xf0;
    rpc_hid.bytes[rpc_hid.length++] = (uint8_t)key;
}

static void rpc_tap(unsigned key)
{
    // Keep an already held keypad digit down across an Alt sequence.
    int held = rpc_hid.held[key] == 1;
    if (held) rpc_scan(key,0);
    rpc_scan(key,1);
    if (!held) rpc_scan(key,0);
}

// UK ROMs need an extra driver for *Keyboard Germany. Leave the guest in
// its normal layout. For symbols without a UK key, use RISC OS's native
// Alt + decimal keypad input (PRM, Character sets, Latin1). The guest
// receives only PS/2 scans, never host-injected SWIs or buffer writes.
static void rpc_de_symbol(unsigned ch)
{
    static const uint8_t pad[] = {0x70,0x69,0x72,0x7a,0x6b,0x73,0x74,0x6c,0x75,0x7d};
    // UK scan + bit 8 if Shift is needed for this symbol.
    static const uint16_t uk[128] = {
        ['&']=0x13d, ['/']=0x04a, ['(']=0x146, [')']=0x145, ['=']=0x055,
        ['?']=0x14a, ['+']=0x155, ['*']=0x13e, ['\'']=0x052, ['<']=0x141,
        ['>']=0x149, [';']=0x04c, [':']=0x14c, ['-']=0x04e, ['_']=0x14e,
        ['@']=0x152, ['{']=0x154, ['[']=0x054, [']']=0x05b, ['}']=0x15b,
        ['\\']=0x061, ['|']=0x161, ['~']=0x15d, ['^']=0x136, [96]=0x00e,
        [',']=0x041
    };
    unsigned target = ch < sizeof uk/sizeof uk[0] ? uk[ch] : 0;
    if (rpc_hid.held[target & 255] == 1) target = 0; // avoid a stray break
    int l = rpc_hid.held[0x12], r = rpc_hid.held[0x59];
    if (!(target & 256)) {
        if (l) rpc_scan(0x12,0);
        if (r) rpc_scan(0x59,0);
    } else if (!l && !r) rpc_scan(0x12,1);
    if (target) {
        rpc_tap(target & 255);
    } else {
        rpc_scan(0x11,1);
        if (ch >= 100) rpc_tap(pad[ch/100]);
        rpc_tap(pad[ch/10 % 10]);
        rpc_tap(pad[ch%10]);
        rpc_scan(0x11,0);
    }
    if (!(target & 256)) {
        if (l) rpc_scan(0x12,1);
        if (r) rpc_scan(0x59,1);
    } else if (!l && !r) rpc_scan(0x12,0);
}

// Translate physical German ISO keys for a UK guest. Unchanged keys,
// Ctrl shortcuts, left Alt, navigation and function keys stay held as
// usual. A translated tap has already emitted a complete break sequence.
// Up to two symbols per make, each 12 bytes + two Shift break/make pairs.
static int rpc_de_make(unsigned key)
{
    static const uint8_t map[128][3] = { // unshifted, shifted, AltGr
        [0x0e]={'^',0xb0,0}, [0x1e]={0,0,0xb2}, [0x26]={0,0xa7,0xb3},
        [0x36]={0,'&',0}, [0x3d]={0,'/','{'}, [0x3e]={0,'(','['},
        [0x46]={0,')',']'}, [0x45]={0,'=','}'}, [0x4e]={0xdf,'?','\\'},
        [0x55]={0xb4,96,0}, [0x15]={0,0,'@'}, [0x54]={0xfc,0xdc,0},
        [0x5b]={'+','*','~'}, [0x4c]={0xf6,0xd6,0}, [0x52]={0xe4,0xc4,0},
        [0x5d]={0,'\'',0}, [0x61]={'<','>','|'}, [0x3a]={0,0,0xb5},
        [0x41]={0,';',0}, [0x49]={0,':',0}, [0x4a]={'-','_',0}
    };
    if (key == 0x111) return 1; // reserve right Alt as AltGr
    if (key >= 128 || key == 0x12 || key == 0x59) return 0;
    if (rpc_hid.held[0x14] || rpc_hid.held[0x114] || rpc_hid.held[0x11] ||
        key == 0x14 || key == 0x11 || key == 0x76) {
        rpc_hid.accent = 0;
        return 0;
    }
    unsigned shift = rpc_hid.held[0x12] || rpc_hid.held[0x59];
    unsigned upper = shift ^ ((rpc_hid.leds >> 2) & 1);
    unsigned letter = key == 0x54 || key == 0x4c || key == 0x52;
    unsigned ch = map[key][rpc_hid.held[0x111] ? 2 : letter ? upper : shift];
    if (key == 0x71 && (rpc_hid.leds & 2) && !shift) ch = ','; // decimal
    if (rpc_hid.accent) {
        static const uint8_t compose[][4] = { // key, circumflex, acute, grave
            {0x1c,0xe2,0xe1,0xe0}, {0x24,0xea,0xe9,0xe8}, {0x43,0xee,0xed,0xec},
            {0x44,0xf4,0xf3,0xf2}, {0x3c,0xfb,0xfa,0xf9}, {0x1a,0,0xfd,0}
        };
        unsigned accent = rpc_hid.accent;
        rpc_hid.accent = 0;
        if (key == 0x66) return 1; // Backspace cancels a dead key
        unsigned col = accent == '^' ? 1 : accent == 0xb4 ? 2 : 3;
        for (unsigned i=0; i<sizeof compose/sizeof compose[0]; ++i) {
            if (compose[i][0] == key && compose[i][col] && !rpc_hid.held[0x111]) {
                rpc_de_symbol(compose[i][col] - 32*upper);
                return 1;
            }
        }
        rpc_de_symbol(accent);
        if (key == 0x29 || ch == accent) return 1;
    }
    if (ch == '^' || ch == 0xb4 || ch == 96) rpc_hid.accent = ch;
    else if (ch) rpc_de_symbol(ch);
    return ch != 0;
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
        if ((rpc_hid.held[key] != 0) == down) continue;
        rpc_hid.index = rpc_hid.length = 0;
        if (!down && rpc_hid.held[key] == 2) {
            rpc_hid.held[key] = 0;
            continue;
        }
        if (!rpc_uk && down && rpc_de_make(key)) {
            rpc_hid.held[key] = 2;
            continue;
        }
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
            unsigned guest = key;
            if (!rpc_uk && (key == 0x35 || key == 0x1a)) guest ^= 0x35 ^ 0x1a;
            rpc_scan(guest,down);
        }
        if (key != 0x177) rpc_hid.held[key] = down;
    }
    *out = rpc_hid.bytes[rpc_hid.index++];
    return 1;
}

static int rpc_key_expect(const uint8_t *bytes, unsigned count)
{
    uint8_t b;
    for (unsigned i=0; i<count; ++i)
        if (!rpc_key_pop(&b) || b != bytes[i]) return 0;
    return !rpc_key_pop(&b);
}

static int rpc_layout_test(void)
{
    static const uint8_t caps[] = {0x58,0xf0,0x58};
    static const uint8_t yz[] = {0x1a,0xf0,0x1a,0x35,0xf0,0x35};
    static const uint8_t at[] = {0x12,0x52,0xf0,0x52,0xf0,0x12};
    static const uint8_t slash[] = {0x59,0xf0,0x59,0x4a,0xf0,0x4a,0x59,0xf0,0x59};
    static const uint8_t acute_e[] = {0x11,0x72,0xf0,0x72,0x7a,0xf0,0x7a,0x7a,0xf0,0x7a,0xf0,0x11}; // 233
    static const uint8_t ae[] = {0x11,0x72,0xf0,0x72,0x72,0xf0,0x72,0x75,0xf0,0x75,0xf0,0x11}; // 228
    static const uint8_t upper_ue[] = {0x11,0x72,0xf0,0x72,0x72,0xf0,0x72,0x70,0xf0,0x70,0xf0,0x11}; // 220
    static const uint8_t uk[] = {0x35,0xf0,0x35,0xe0,0x11,0xe0,0xf0,0x11};
    rpc_uk = 0;
    rpc_input_reset();
    rpc_input_event(0x01000235); rpc_input_event(0x01000035);
    rpc_input_event(0x0100021a); rpc_input_event(0x0100001a);
    if (!rpc_key_expect(yz,sizeof yz)) return 1;
    rpc_input_event(0x01000311); rpc_input_event(0x01000215);
    rpc_input_event(0x01000111); rpc_input_event(0x01000015);
    if (!rpc_key_expect(at,sizeof at)) return 1;
    rpc_input_event(0x01000259); rpc_input_event(0x0100023d);
    rpc_input_event(0x01000059); rpc_input_event(0x0100003d);
    if (!rpc_key_expect(slash,sizeof slash)) return 1;
    rpc_input_event(0x01000255); rpc_input_event(0x01000055);
    rpc_input_event(0x01000224); rpc_input_event(0x01000024);
    if (!rpc_key_expect(acute_e,sizeof acute_e)) return 1;
    rpc_input_event(0x01000252); rpc_input_event(0x01000052);
    if (!rpc_key_expect(ae,sizeof ae)) return 1;
    rpc_key_command(0xf3); rpc_key_command(4); // rate, not LEDs
    rpc_key_command(0xed);
    if (rpc_key_leds()) return 1;
    rpc_key_command(4);
    if (rpc_key_leds() != 1) return 1;
    rpc_key_command(0xed);
    rpc_key_command(2); // Num on, Caps off
    rpc_input_event(0x01000258); rpc_input_event(0x01000058);
    if (!rpc_key_expect(caps,sizeof caps) || rpc_key_leds() != 2) return 1;
    rpc_key_command(0xed); rpc_key_command(6); // only guest feedback toggles Caps
    if (rpc_key_leds() != 3) return 1;
    rpc_input_event(0x01000254); rpc_input_event(0x01000054);
    if (!rpc_key_expect(upper_ue,sizeof upper_ue)) return 1;
    rpc_key_command(0xed); rpc_key_command(2);
    rpc_input_event(0x01000252); rpc_input_event(0x01000052);
    if (!rpc_key_expect(ae,sizeof ae) || rpc_key_leds() != 2) return 1;
    rpc_key_command(0xed); rpc_key_command(3);
    if (rpc_key_leds() != 6) return 1;
    rpc_key_command(0xff);
    if (rpc_key_leds()) return 1;
    rpc_uk = 1;
    rpc_input_event(0x01000235); rpc_input_event(0x01000035);
    rpc_input_event(0x01000311); rpc_input_event(0x01000111);
    if (!rpc_key_expect(uk,sizeof uk)) return 1;
    puts("PASS: DE QWERTZ, AltGr, Latin1, UK passthrough and guest PS/2 lock LEDs");
    return 0;
}

static int rpc_function_keys_test(void)
{
    static const uint8_t keys[] = {
        0x05,0x06,0x04,0x0c,0x03,0x0b,0x83,0x0a,0x01,0x09,0x78,0x07
    };
    for (rpc_uk=0; rpc_uk<=1; ++rpc_uk) {
        rpc_input_reset();
        for (unsigned i=0; i<sizeof keys; ++i) {
            uint8_t scan[] = {keys[i],0xf0,keys[i]};
            rpc_input_event(0x01000200 | keys[i]);
            rpc_input_event(0x01000200 | keys[i]); // duplicate make
            rpc_input_event(0x01000000 | keys[i]);
            if (!rpc_key_expect(scan,sizeof scan)) return 1;
        }
        static const uint8_t ctrl_f12[] = {0x14,0x07,0xf0,0x07,0xf0,0x14};
        rpc_input_event(0x01000214); rpc_input_event(0x01000207);
        rpc_input_event(0x01000007); rpc_input_event(0x01000014);
        if (!rpc_key_expect(ctrl_f12,sizeof ctrl_f12)) return 1;
        // Main may send the GUI make before it opens the OSD. Focus
        // loss must release it, even when the real break comes later.
        for (unsigned gui=0x1f; gui<=0x27; gui+=8) {
            uint8_t press[] = {0xe0,gui}, release[] = {0xe0,0xf0,gui};
            rpc_input_event(0x01000300 | gui);
            if (!rpc_key_expect(press,sizeof press)) return 1;
            rpc_input_event(0x03000000);
            rpc_input_event(0x01000100 | gui);
            rpc_input_event(0x01000007);
            if (!rpc_key_expect(release,sizeof release)) return 1;
        }
    }
    puts("PASS: F1-F12 DE/UK make/break, Ctrl+F12 and both GUI releases on OSD focus");
    return 0;
}

static int rpc_input_selftest(void)
{
    static const uint8_t chord[] = {0x12,0x1c,0xf0,0x1c,0xe0,0x75};
    static const uint8_t released[] = {0xf0,0x12,0xe0,0xf0,0x75};
    static const uint8_t special[] = {0xe1,0x14,0x77,0xe1,0xf0,0x14,0xf0,0x77,
                                      0xe0,0x12,0xe0,0x7c,0xe0,0xf0,0x7c,0xe0,0xf0,0x12};
    uint16_t x = position[0], y = position[1];
    uint8_t b;
    int failed = 1, saved_uk = rpc_uk;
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
    failed = rpc_layout_test() || rpc_function_keys_test();
done:
    rpc_uk = saved_uk;
    position[0] = x; position[1] = y;
    rpc_input_reset();
    return failed;
}
