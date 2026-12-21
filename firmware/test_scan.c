// SPDX-License-Identifier: GPL-2.0-only
// Differential test of dirty page publication. No MMIO or physical DDR.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>

static uint32_t banks[2][VGA_WORDS], out[VGA_WORDS], ref[VGA_WORDS];
static unsigned seed = 0x4811c08u;
static unsigned mix(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static void setup(void)
{
    display.bounds = 15;
    display.raw[0x83] = 128;
    display.raw[0x84] = 768;
    display.raw[0x93] = 33;
    display.raw[0x94] = 513;
    display.raw[0xe0] = 0xe0001474;
    video_ctrl = 0x78;
    video_addr[2] = video_addr[3] = VRAM;
    video_addr[1] = VRAM + 640*480 - 2048;
    cursor.addr = RAM;
    for (unsigned i=0; i<256; ++i) display.palette[i] = mix() & 0x00ffffff;
    for (unsigned i=0; i<1024; ++i) main_ram[i] = mix();
}

static void draw_cursor_test(unsigned n)
{
    display.raw[0x86] = 110 + n%690;
    display.raw[0x96] = 21 + n%500;
    display.raw[0x97] = display.raw[0x96] + 24;
    main_ram[n % 48] ^= 0x17224386;
}

static void compare(void)
{
    struct hdmi_port p = { .vga = { banks[0], banks[1] } };
    setup();
    for (unsigned i=0; i<1024; ++i) {
        if (i%32 == 0) {
            // Change the DMA base, mirror, alignment, ring length or bpp.
            setup();
            switch (i/32 % 8) {
            case 1: video_addr[3] += 1024; video_addr[1] += 1024; break;
            case 2: video_addr[3] += 640; video_addr[1] += 640; break;
            case 3: video_addr[3] += 2*MIB-3072; video_addr[1] += 2*MIB-3072; break;
            case 4: video_addr[3] += 4096; break;
            case 5: display.raw[0xe0] -= 0x20; break;
            case 6: video_addr[3] += 6*MIB; video_addr[1] += 6*MIB; break;
            }
        }
        if (i%7 == 0) { // palette only
            display.palette[mix()%256] = mix() & 0xffffff;
        } else if (i%7 == 1) { // redraw pens with no movement
            display.raw[0x50 + 16*(mix()%3)] = mix() & 0xffffff;
        } else if (i%7 == 2) { // same coordinates, different shape
            main_ram[0] = mix();
        } else if (i%7 == 3) {
            cursor.addr = 0;
        } else {
            cursor.addr = RAM;
            draw_cursor_test(mix());
            for (unsigned j=0; j<32; ++j) {
                unsigned addr = video_addr[3] + mix()%(640*480);
                if (j&1) writememfb(addr, mix());
                else writememfl(addr, mix());
            }
        }
        int depth = hdmi_vga(&p,out,cursor_view());
        assert(depth > 0 && depth == vidc_vga(ref));
        assert(!memcmp(ref,out,sizeof ref));
        assert(!!p.direct == ((i/32%8 <= 1) || (i/32%8 >= 6)));
        // Feed slots in unpredictable order to keep old changes outstanding.
        unsigned bank = mix() & 1;
        hdmi_copy(&p,bank,out,VGA_WORDS);
        assert(!memcmp(ref,banks[bank],sizeof ref));
    }
    puts("PASS: 1024 native, mirrored, wrapped and lower-depth frames, both banks, palette and cursor");
}

static void detach(void)
{
    uint32_t status[1024] = {0,IB_ID};
    struct hdmi_port p = { .status = status, .heartbeat_ms = 9, .check_ms = 200 };
    assert(hdmi_online(&p,58));
    status[0] = 1u << 24;
    assert(hdmi_online(&p,99));
    status[0] = 0;
    assert(!hdmi_online(&p,99) && p.detached && hdmi_stop);
    p.detached = hdmi_stop = status[1] = 0;
    assert(!hdmi_online(&p,12) && p.detached && hdmi_stop);
    p.detached = hdmi_stop = 0;
    rpc_drain(&p);
    assert(p.detached && hdmi_stop && !status[PCM_CONTROL] && !status[IB_HEADER]);
    puts("PASS: no publication after stopped heartbeat, signature or input loss");
}

int main(void)
{
    video = calloc(1,2*MIB);
    main_ram = calloc(1,128*MIB);
    assert(video && main_ram);
    compare();
    detach();
    free(video);
    free(main_ram);
    return 0;
}
