// SPDX-License-Identifier: GPL-2.0-only
// Included by icebird.c after the VIDC20 and cursor definitions.
// One snapshot has 81920 bytes of packed indices and one 256-byte palette block.
static uint32_t vidc_rgb(uint32_t v)
{
    return ((v & 255) << 16) | (v & 0xff00) | ((v >> 16) & 255);
}

static unsigned vidc_nearest(const uint32_t *palette, uint32_t colour)
{
    unsigned best = 0, distance = 3*255*255 + 1;
    for (unsigned i = 0; i < 16; ++i) {
        int r = (int)(palette[i] >> 16) - (int)(colour >> 16);
        int g = (int)((palette[i] >> 8) & 255) - (int)((colour >> 8) & 255);
        int b = (int)(palette[i] & 255) - (int)(colour & 255);
        unsigned d = r*r + g*g + b*b;
        if (d < distance) { distance = d; best = i; }
    }
    return best;
}

// Sample the guest state between CPU batches. Never issue guest reads, change
// guest memory or advance the DMA pointers. Both host and link are little-endian.
static int vidc_frame(uint32_t out[20544])
{
    unsigned ctrl = display.raw[0xe0], format = (ctrl >> 5) & 7;
    if (!ctrl || !(video_ctrl & 0x20) || display.bounds != 15 || format > 2 ||
        (display.raw[0x84] & 0x3ffe) - (display.raw[0x83] & 0x3ffe) != 640 ||
        (display.raw[0x94] & 0x1fff) - (display.raw[0x93] & 0x1fff) != 256)
        return 0;
    unsigned bpp = 1u << format, bytes = 640*256/8 * bpp;
    unsigned init = video_addr[3] & 0x1fffffffu, offset = init & (2*MIB-1);
    unsigned end = video_addr[1];
    if (init - VRAM >= 16*MIB || end - VRAM >= 16*MIB ||
        offset + bytes > 2*MIB || init + bytes > end + 2048) return 0;
    const uint8_t *src = (const uint8_t *)video + offset;
    uint8_t *pixels = (uint8_t *)out;
    uint32_t *palette = out + 20480;
    memset(palette, 0, 256);
    for (unsigned i = 0; i < (1u << bpp); ++i)
        palette[i] = vidc_rgb(display.palette[i]);

    if (bpp == 1) {
        // One source byte becomes eight low-nibble-first indices.
        static uint32_t expand[256];
        if (!expand[255]) {
            for (unsigned v = 0; v < 256; ++v)
                for (unsigned bit = 0; bit < 8; ++bit)
                    expand[v] |= ((v >> bit) & 1u) << (bit * 4);
        }
        for (unsigned i = 0; i < bytes; ++i) out[i] = expand[src[i]];
    } else if (bpp == 2) {
        for (unsigned i = 0; i < bytes; ++i) {
            unsigned v = src[i];
            pixels[2*i]   = (v & 3) | ((v & 12) << 2);
            pixels[2*i+1] = ((v >> 4) & 3) | ((v >> 2) & 0x30);
        }
    } else {
        memcpy(pixels, src, bytes);
    }

    struct cursor_view p = cursor_view();
    if (!p.shape) return bpp;
    // At 4 bpp all 16 entries belong to the desktop. Approximate the three
    // pointer colours in that case without recolouring any desktop pixels.
    unsigned map[4] = {0,13,14,15};
    for (unsigned i = 1; i <= 3; ++i) {
        uint32_t rgb = vidc_rgb(display.raw[0x40 + i*16]);
        if (bpp == 4) map[i] = vidc_nearest(palette, rgb);
        else palette[map[i]] = rgb;
    }
    for (int y = 0; y < 256; ++y) {
        int line = y - p.y;
        if (line < 0 || line >= p.height) continue;
        const uint8_t *shape = p.shape + 8*line;
        for (unsigned x = 0; x < 32; ++x) {
            unsigned dest = (unsigned)p.x + x;
            unsigned idx = (shape[x/4] >> (2*(x%4))) & 3;
            if (!idx || dest >= 640) continue;
            unsigned pos = 320*y + dest/2, shift = 4*(dest & 1);
            pixels[pos] = (pixels[pos] & ~(15u << shift)) | (map[idx] << shift);
        }
    }
    return bpp;
}

// Standalone fixture for QEMU and the DDR simulation. Leave an indexed frame
// ready for export. The self-test process never opens a ROM or /dev/mem.
static int vidc_frame_selftest(void)
{
    uint32_t out[20544];
    uint32_t *palette = out + 20480;
    uint8_t *src = (uint8_t *)video + 0x1000;
    display.bounds = 15;
    display.raw[0x83] = 242; display.raw[0x84] = 882;
    display.raw[0x93] = 37;  display.raw[0x94] = 293;
    display.raw[0xe0] = 0xe0001414;
    video_ctrl = 0x78;
    video_addr[1] = VRAM + 0x1000 + 81920 - 2048;
    video_addr[2] = video_addr[3] = VRAM + 0x1000;
    if (vidc_frame(out) != 1) return 1;
    display.raw[0x94]--;
    if (vidc_frame(out)) return 1;
    display.raw[0x94]++;
    video_addr[3] = VRAM + 2*MIB - 16;
    video_addr[1] = VRAM + 2*MIB;
    if (vidc_frame(out)) return 1;
    video_addr[3] = VRAM + 0x1000;
    video_addr[1] = video_addr[3] + 81920 - 2048;
    display.raw[0xe0] = 0xe0001434;
    src[0] = 0xe4; src[1] = 0x1b;
    if (vidc_frame(out) != 2 || out[0] != 0x01233210) return 1;
    display.raw[0xe0] = 0xe0001454;
    if (vidc_frame(out) != 4 || (out[0] & 0xffff) != 0x1be4) return 1;

    display.raw[0xe0] = 0xe0001414;
    display.palette[0] = 0x341208;
    display.palette[1] = 0x85e2fc;
    video_addr[1] = video_addr[3] + 20480 - 2048;
    for (unsigned y = 0; y < 256; ++y)
        for (unsigned x = 0; x < 80; ++x)
            src[y*80+x] = (uint8_t)(x*17 + y*53);
    cursor.addr = RAM + 0x3800;
    display.raw[0x86] = 241; // origin (-1,-1)
    display.raw[0x96] = 36; display.raw[0x97] = 39;
    display.raw[0x50] = 0x500000ff;
    display.raw[0x60] = 0x6000ff00;
    display.raw[0x70] = 0x70ff0000;
    uint8_t *shape = (uint8_t *)main_ram + 0x3800;
    memset(shape, 0, 24);
    shape[0] = 0xff; shape[8] = 0xe7; // clipped 3, then 1, 2, 3
    if (vidc_frame(out) != 1 || out[0] != 0xfed ||
        palette[0] != 0x081234 || palette[1] != 0xfce285 ||
        palette[13] != 0xff0000 || palette[14] != 0xff00 ||
        palette[15] != 0xff) return 1;
    for (unsigned i = 16; i < 64; ++i) if (palette[i]) return 1;
    for (unsigned i = 3; i < 640*256; ++i)
        if (((out[i/8] >> (4*(i%8))) & 15) != ((src[i/8] >> (i%8)) & 1))
            return 1;
    return 0;
}
