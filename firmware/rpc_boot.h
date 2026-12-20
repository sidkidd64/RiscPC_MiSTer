// SPDX-License-Identifier: GPL-2.0-only
// This configuration exists in the emulated PCF8583 for one run only.
// OS_Byte CMOS locations start at physical 0x40 and skip 16 RTC bytes.
static int module_title(unsigned base, const char *name)
{
    uint32_t off = image[(base + 0x10)/4];
    size_t n = strlen(name) + 1;
    return off >= 0x14 && off <= ROMSIZE - base - n &&
           !memcmp((uint8_t *)image + base + off, name, n);
}

static void configure_display(int mono)
{
    // Match the WindowManager and Desktop headers of the English 3.70 ROM
    // before selecting its startup module. No code or ROM data is patched.
    int direct = !mono && module_title(0x0faf2c,"WindowManager") &&
                          module_title(0x10e63c,"Desktop");
    bus.ram[0x12] = 2;                     // 194 MouseStep
    bus.ram[0xc5] = mono ? 0 : (3 << 2);  // 133 VGA, separate sync
    bus.ram[0xf9] = direct ? 10 : 0;      // 185 Language
    bus.ram[0x13] &= ~0x10;                // 195 use numbered mode
    bus.ram[0x14] = mono ? 0 : 28;        // 196 Mode and WimpMode
    unsigned sum = 1;
    for (unsigned i = 16; i < 256; ++i)
        if (i != 0x3f) sum += bus.ram[i];
    bus.ram[0x3f] = (uint8_t)sum;
    printf("CMOS mode=%u monitor=%u language=%u checksum=%02x startup=%s\n",
           bus.ram[0x14],bus.ram[0xc5] >> 2,bus.ram[0xf9],bus.ram[0x3f],
           direct ? "Desktop" : "prompt");
}

// Fallback for ROMs which return to Supervisor. Require an isolated '*'
// on a text row, allowing either normal or double-height glyphs, a cursor
// immediately after the star and either text polarity. Never type in Wimp.
static int vga_prompt(void)
{
    static uint32_t snapshot[VGA_WORDS];
    static const uint8_t star[] = {0,0x18,0x7e,0x3c,0x7e,0x18,0,0};
    if (vidc_vga(snapshot) != 8) return 0;
    const uint8_t *pixels = (const uint8_t *)snapshot;
    for (unsigned scale = 1; scale <= 2; ++scale) {
        for (unsigned line = 8; line <= 480 - 8*scale; ++line) {
            const uint8_t *p = pixels + 640*line;
            uint8_t bg = p[0], fg = p[640*scale+3];
            if (fg == bg) continue;
            unsigned row;
            for (row = 0; row < 8*scale; ++row) {
                unsigned x;
                for (x = 0; x < 8; ++x)
                    if (p[x] != ((star[row/scale] & (1u<<x)) ? fg : bg)) break;
                if (x != 8) break;
                for (x = 16; x < 640 && p[x] == bg; ++x) {}
                if (x != 640) break;
                p += 640;
            }
            if (row == 8*scale) return 1;
        }
    }
    return 0;
}

// Called after the 8 bpp test fixture, without starting an OS.
static void boot_selftest(void)
{
    if (vga_prompt()) fatal("Colour chart mistaken for Supervisor prompt\n");
    static const uint8_t rows[8] = {0,0x18,0x7e,0x3c,0x7e,0x18,0,0};
    uint8_t *base = (uint8_t *)video + 56*640;
    memset(base,0xff,16*640);
    for (unsigned y=0; y<16; ++y)
        for (unsigned x=0; x<8; ++x)
            if (rows[y/2] & (1u<<x)) base[y*640+x] = 0;
    if (!vga_prompt()) fatal("VGA prompt missing\n");
    base[3*640 + 16] = 0;
    if (vga_prompt()) fatal("Unexpected VGA prompt match\n");
    configure_display(0);
    if (bus.ram[0x3f] != 43 || bus.ram[0xf9]) fatal("CMOS fallback failed\n");
    configure_display(1);
    if (bus.ram[0x3f] != 3 || bus.ram[0x14]) fatal("Mono fallback failed\n");
    puts("PASS: Mode 28, unknown ROM, mono fallback and VGA Supervisor detection");
}
