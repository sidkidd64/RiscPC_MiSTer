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

// Acorn PRM 5a ch.104: logical CMOS 134, 200 and 146 respectively.
// The PCF8583 address wraps from 0xff to 0x10, skipping the RTC.
enum { RPC_FONT_SIZE = 0xc6, RPC_FONT_MAX = 0x18, RPC_RMA_EXTRA = 0xd2 };
static unsigned rpc_reserve_profile, rpc_reserve_seeded;

// These are settings, not measured free space. !Boot or an application
// can resize areas independently of CMOS. Never reapply during a run.
static void rpc_reserve_report(const char *phase)
{
    if (!rpc_reserve_profile) return;
    printf("CMOS reserve phase=%s seeded=%u font_min_KiB=%u "
           "font_max_KiB=%u rma_extra_pages=%u\n",phase,rpc_reserve_seeded,
           4u*bus.ram[RPC_FONT_SIZE],4u*bus.ram[RPC_FONT_MAX],
           (unsigned)bus.ram[RPC_RMA_EXTRA]);
}

static void rpc_reserve_setup(int direct, unsigned drives, int noboot)
{
    rpc_reserve_seeded=0;
    rpc_reserve_profile=direct && drives && !noboot &&
        rpc_profile->cpu==CPUModel_SA110 && rpc_ram_bytes==128*MIB;
    if (!rpc_reserve_profile) return;
    const char *setting=getenv("RISCPC_RESERVE");
    if ((setting && strcmp(setting,"1")) || bus.ram[RPC_FONT_SIZE] ||
        bus.ram[RPC_FONT_MAX] || bus.ram[RPC_RMA_EXTRA]) return;

    // Trial values from PRM ch.61 (*Configure FontSize/FontMax) and
    // ch.16 (*Configure RMASize). Risc PC pages are 4 KiB. Only the
    // volatile, unconfigured desktop profile starts with this reserve.
    bus.ram[RPC_FONT_SIZE]=32/4;
    bus.ram[RPC_FONT_MAX]=256/4;
    bus.ram[RPC_RMA_EXTRA]=128/4;
    rpc_reserve_seeded=1;
}

static void configure_machine(int mono, unsigned drives, int noboot)
{
    // Match the WindowManager and Desktop headers of the English 3.70 ROM
    // before selecting its startup module. No code or ROM data is patched.
    int direct = !mono && module_title(0x0faf2c,"WindowManager") &&
                          module_title(0x10e63c,"Desktop");
    bus.ram[0x12] = 2;                     // 194 MouseStep
    // Allow Mode 36 (768x288) and Mode 28 (640x480) on the same
    // guest monitor. SVGA-capable links select the native raster independently.
    bus.ram[0xc5] = mono ? 0 : ((rpc_multisync ? 1 : 3) << 2);
    bus.ram[0xf9] = direct ? 10 : 0;      // 185 Language
    bus.ram[0x13] &= ~0x10;                // 195 use numbered mode
    bus.ram[0x14] = mono ? 0 : 28;        // 196 Mode and WimpMode
    // RISC OS 3 PRM, CMOS allocation. IDE is optional and its count
    // must match the selected drives before ADFS probes the controller.
    bus.ram[0x45] = drives ? 8 : 0;        // 5 filing system, 8 = ADFS
    // PRM vol. 5a, ch. 104, CMOS 11. Bits 3..5 = 010 for *Configure
    // NoCaps, bits 0..2 select the ADFS drive. Leave live locks to RISC OS.
    bus.ram[0x4b] = (bus.ram[0x4b] & 0xc0) | (2u << 3) | (drives ? 4 : 0);
    // CMOS 135: bits 0..2 report the number of floppy drives, even if empty.
    bus.ram[0xc7] = (bus.ram[0xc7] & 0x38) | (drives << 6) | fdc.installed;
    bus.ram[0x50] = 2 | ((drives && !noboot) ? 16 : 0); // Loud, Boot
    bus.ram[0xc4] = 0x20;                 // 132 serial 16-bit DAC
    // SoundChannels adds 1 to the low nibble of CMOS byte 148.
    // Voice 1 is normally WaveSynth-Beep on the system bell channel.
    bus.ram[0xd4] = 0xc0;                 // speaker on, volume 4, voice 1
    if (drives) bus.ram[0xc5] |= 2;        // retain numbered mode during !Boot
    rpc_reserve_setup(direct,drives,noboot);
    const char *trace=getenv("RISCPC_RMA_TRACE");
    rpc_trace70=rpc_reserve_profile && trace && !strcmp(trace,"1");
    if (rpc_trace70) puts("RMA trace enabled");
    unsigned sum = 1;
    for (unsigned i = 16; i < 256; ++i)
        if (i != 0x3f) sum += bus.ram[i];
    bus.ram[0x3f] = (uint8_t)sum;
    printf("CMOS mode=%u monitor=%u language=%u checksum=%02x startup=%s NoCaps=%d\n",
           bus.ram[0x14],bus.ram[0xc5] >> 2,bus.ram[0xf9],bus.ram[0x3f],
           direct ? "Desktop" : "prompt", (bus.ram[0x4b]&0x38)==0x10);
    printf("CMOS IDEDiscs=%u ADFS=%s Boot=%s Sound=16bit Loud BellVoice=%u Volume=%u Floppies=%u\n",
           drives, drives ? ":4" : "off", (bus.ram[0x50]&16) ? "on" : "off",
           1u+(bus.ram[0xd4]&15), (bus.ram[0xd4]>>4)&7u,fdc.installed);
    rpc_reserve_report("boot");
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
    bus.ram[0x4b] = 0x28; // discard stale Caps and ShCaps in CMOS
    configure_machine(0,2,0);
    if (bus.ram[0xc4] != 0x20 || bus.ram[0xd4] != 0xc0)
        fatal("Expected 16-bit DAC and bell voice 1 at volume 4\n");
    if (bus.ram[0x3f] != 187 || bus.ram[0xc7] != 128 || bus.ram[0x4b] != 0x14 ||
        bus.ram[0x45] != 8 || bus.ram[0x50] != 18) fatal("Dual IDE CMOS failed\n");
    rpc_multisync = 1;
    configure_machine(0,1,0);
    if (bus.ram[0xc5] != 6 || bus.ram[0x14] != 28 || bus.ram[0x4b] != 0x14 ||
        bus.ram[0x3f] != 115 || bus.ram[0x50] != 18)
        fatal("Multisync !Boot and NoCaps failed\n");
    rpc_multisync = 0;
    configure_machine(0,1,1);
    if (bus.ram[0x3f] != 107 || bus.ram[0x4b] != 0x14 || bus.ram[0xc7] != 64 || bus.ram[0x50] != 2)
        fatal("ADFS without !Boot failed\n");
    configure_machine(0,0,0);
    if (bus.ram[0x3f] != 29 || bus.ram[0x4b] != 0x10 || bus.ram[0xf9]) fatal("CMOS fallback failed\n");
    configure_machine(1,0,0);
    if (bus.ram[0x3f] != 245 || bus.ram[0x4b] != 0x10 || bus.ram[0x14]) fatal("Mono fallback failed\n");
    puts("PASS: CMOS, dual IDE, !Boot, 16-bit sound, bell voice 1, Mode 28, VGA Supervisor detection and NoCaps");
}
