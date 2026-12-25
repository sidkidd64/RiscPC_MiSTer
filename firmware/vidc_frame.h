// SPDX-License-Identifier: GPL-2.0-only
// Included by icebird.c after the VIDC20 and cursor definitions.
// Both transports use 32-bit little-endian 0x00RRGGBB palette entries.
// CTRL[7:5] is a VIDC20 register code, distinct from the OS mode
// selector's log2bpp. In particular a 32-bit pixel uses code 6.
static unsigned vidc_depth(uint32_t ctrl)
{
    static const uint8_t depth[8] = {1,2,4,8,16,0,32,0};
    return depth[(ctrl >> 5) & 7];
}

static uint32_t vidc_rgb(uint32_t v)
{
    return ((v & 255) << 16) | (v & 0xff00) | ((v >> 16) & 255);
}

static unsigned vidc_nearest(const uint32_t *palette, unsigned count, uint32_t colour)
{
    unsigned best = 0, distance = 3*255*255 + 1;
    for (unsigned i = 0; i < count; ++i) {
        int r = (int)(palette[i] >> 16) - (int)(colour >> 16);
        int g = (int)((palette[i] >> 8) & 255) - (int)((colour >> 8) & 255);
        int b = (int)(palette[i] & 255) - (int)(colour & 255);
        unsigned d = r*r + g*g + b*b;
        if (!d) return i;
        if (d < distance) { distance = d; best = i; }
    }
    return best;
}

// IOMD Functional Specification 4.9: VIDEND is the *last transfer*,
// not an exclusive byte limit. Only its low 24 address bits participate
// in the comparison. VIDINIT bit 30 is not part of the address.
static int vidc_dram(uint32_t init)
{
    return init - RAM < rpc_ram_bytes;
}

static unsigned vidc_transfer(uint32_t init)
{
    if (vidc_dram(init)) return 16;
    // VIDCR reads include reserved bits 0x50. For this 2 MiB machine,
    // default to two-bank VRAM if a mode leaves the increment unset.
    unsigned inc = video_ctrl & 15;
    return inc && !(inc & (inc-1)) ? inc*256 : 2048;
}

static uint32_t vidc_end(uint32_t init)
{
    return ((init & 0x1f000000u) | (video_addr[1] & 0xffffffu)) + vidc_transfer(init);
}

// Sample the guest state between CPU batches. Never issue guest reads, change
// guest memory or advance the DMA pointers. Both host and link are little-endian.
static int vidc_frame(uint32_t out[20544])
{
    unsigned ctrl = display.raw[0xe0], bpp = vidc_depth(ctrl);
    if (!ctrl || !(video_ctrl & 0x20) || display.bounds != 15 || !bpp || bpp > 4 ||
        (display.raw[0x84] & 0x3ffe) - (display.raw[0x83] & 0x3ffe) != 640 ||
        (display.raw[0x94] & 0x1fff) - (display.raw[0x93] & 0x1fff) != 256)
        return 0;
    unsigned bytes = 640*256/8 * bpp;
    unsigned init = video_addr[3] & 0x1fffffffu, offset = init & (2*MIB-1);
    unsigned end = vidc_end(init);
    if (init - VRAM >= 16*MIB || end > VRAM + 16*MIB ||
        offset + bytes > 2*MIB || init + bytes > end) return 0;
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
        if (bpp == 4) map[i] = vidc_nearest(palette, 16, rgb);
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

// The display may span the end of the DMA ring and the end of physical
// VRAM independently. A single scan must fit in the 2 MiB backing store.
static int vidc_dma_valid(unsigned bytes, uint32_t addr, uint32_t start, uint32_t end)
{
    if (bytes > 2*MIB || addr < VRAM || end < VRAM + vidc_transfer(addr) ||
        end > VRAM + 16*MIB || addr >= end) return 0;
    return bytes <= end - addr ||
           (start - VRAM < 16*MIB && start <= addr && bytes <= end - start);
}

// Main-memory video has no VRAM mirror and may occupy any single
// 16 MiB window of the fitted SIMM. Never follow DMA into I/O or ROM.
static int vidc_dram_valid(unsigned bytes, uint32_t addr, uint32_t start, uint32_t end)
{
    uint32_t base = addr & 0xff000000u;
    return vidc_dram(addr) && addr < end && end <= base + 16*MIB &&
           (bytes <= end - addr ||
            (start >= base && start <= addr && bytes <= end - start));
}

// A cursor can change shape or pens even with an unchanged pixel plane.
// Use exact pen colours on RGB scanout. Indexed scanout preserves all
// 256 guest pens, including entries not currently visible on screen.
static void vidc_pointer(uint32_t *out, struct cursor_view p, unsigned width,
                         int height, const uint32_t *palette, unsigned repeat)
{
    if (!p.shape) return;
    unsigned map[4] = {0};
    for (unsigned i = 1; i <= 3; ++i) {
        uint32_t rgb = vidc_rgb(display.raw[0x40 + i*16]);
        map[i] = palette ? vidc_nearest(palette,256,rgb) : rgb;
    }
    int first = p.y < 0 ? 0 : p.y, last = p.y + p.height;
    if (last > height) last = height;
    for (int y = first; y < last; ++y) {
        const uint8_t *shape = p.shape + 8*(y-p.y);
        for (unsigned x = 0; x < 32; ++x) {
            unsigned dest = (unsigned)p.x + x;
            unsigned idx = (shape[x/4] >> (2*(x%4))) & 3;
            if (!idx || dest >= width) continue;
            unsigned pixel = width*y + dest;
            if (repeat == 2) {
                uint8_t *pair = (uint8_t *)out + pixel*2;
                pair[0] = pair[1] = map[idx];
            } else if (palette) ((uint8_t *)out)[pixel] = map[idx];
            else out[pixel] = map[idx];
        }
    }
}

static void vidc_composite(uint32_t *out, struct cursor_view p, unsigned width, int height)
{
    uint32_t *palette = out + width*height/4;
    for (unsigned i = 0; i < 256; ++i)
        palette[i] = vidc_rgb(display.palette[i]);
    vidc_pointer(out,p,width,height,palette,1);
}

static uint32_t vidc_rgb332(unsigned i)
{
    return ((i >> 5)*255/7 << 16) | (((i >> 2) & 7)*255/7 << 8) | ((i & 3)*85);
}

// 320x480 at 16 bpp has exactly the same byte stride as the 640x480
// indexed link. Each guest pixel is sampled twice. Combine green and
// blue into a 4 KiB table indexed by bits 15:4, leaving red at bits 7:0.
// Both tables fit in L1 even for arbitrary VIDC20 component mappings.
struct vidc_pair_lut { uint8_t r[256], gb[4096]; };

static void vidc_pair_init(struct vidc_pair_lut *lut, uint32_t *palette)
{
    for (unsigned i=0; i<256; ++i) {
        palette[i] = vidc_rgb332(i);
        lut->r[i] = display.palette[i] & 0xe0;
        unsigned b = (display.palette[i] >> 22) & 3;
        for (unsigned j=0; j<16; ++j) {
            unsigned k = i*16+j;
            lut->gb[k] = b | ((display.palette[k & 255] >> 11) & 0x1c);
        }
    }
}

static void vidc_pairs(uint32_t *dst, const uint8_t *src, unsigned words,
                       const struct vidc_pair_lut *lut)
{
    for (unsigned i=0; i<words; ++i, src+=4) {
        uint32_t v;
        memcpy(&v,src,sizeof v); // DMA can start mid-word.
        unsigned a = lut->r[v & 255] | lut->gb[(v >> 4) & 4095];
        unsigned b = lut->r[(v >> 16) & 255] | lut->gb[v >> 20];
        dst[i] = (a | (b << 16)) * 0x0101u;
    }
}

// VIDC20 component tables are programmable, even at 32 bpp. At 16 bpp
// the three overlapping byte indices are bits 7:0, 11:4 and 15:8.
struct vidc_lut { uint32_t r[256], g[256], b[256]; };

static void vidc_lut_init(struct vidc_lut *lut)
{
    for (unsigned i=0; i<256; ++i) {
        uint32_t v = display.palette[i];
        lut->r[i] = (v & 255) << 16;
        lut->g[i] = v & 0xff00;
        lut->b[i] = (v >> 16) & 255;
    }
}

static void vidc_truecolour(uint32_t *dst, const uint8_t *src, unsigned words,
                            unsigned bpp, const struct vidc_lut *lut)
{
    if (bpp == 32) {
        for (unsigned i=0; i<words; ++i, src+=4)
            dst[i] = lut->r[src[0]] | lut->g[src[1]] | lut->b[src[2]];
    } else {
        for (unsigned i=0; i<words; ++i, src+=2) {
            unsigned green = (src[0] >> 4) | ((src[1] & 15) << 4);
            dst[i] = lut->r[src[0]] | lut->g[green] | lut->b[src[1]];
        }
    }
}

// Native transport uses one byte per pixel followed by the full 1 KiB palette.
// VIDC20's bottom byte is red. At 8 bpp each VRAM byte is already the
// correct palette index, including any tints programmed by RISC OS.
static int vidc_indexed(uint32_t *out, int svga)
{
    unsigned width = svga ? 800 : 640, height = svga ? 600 : 480;
    unsigned ctrl = display.raw[0xe0], bpp = vidc_depth(ctrl);
    if (!ctrl || !(video_ctrl & 0x20) || display.bounds != 15 || !bpp || bpp > 8 ||
        (display.raw[0x84] & 0x3ffe) - (display.raw[0x83] & 0x3ffe) != width ||
        (display.raw[0x94] & 0x1fff) - (display.raw[0x93] & 0x1fff) != height)
        return 0;

    // VRAM DMA starts at VIDINIT, wrapping at VIDEND + one transfer
    // to VIDSTART. Also split at physical 2 MiB mirror boundaries.
    unsigned remaining = width*height/8 * bpp;
    uint32_t addr = video_addr[3] & 0x1fffffffu;
    uint32_t start = video_addr[2], end = vidc_end(addr);
    int dram = vidc_dram(addr);
    if (dram) {
        if (!vidc_dram_valid(remaining,addr,start,end)) return 0;
    } else if (!vidc_dma_valid(remaining,addr,start,end)) return 0;

    const uint8_t *base = (const uint8_t *)(dram ? main_ram : video);
    uint8_t *dst = (uint8_t *)out;
    while (remaining) {
        unsigned offset = dram ? addr - RAM : (addr - VRAM) & (2*MIB-1);
        unsigned n = end - addr;
        if (n > remaining) n = remaining;
        if (!dram && n > 2*MIB - offset) n = 2*MIB - offset;
        const uint8_t *src = base + offset;
        if (bpp == 8) {
            memcpy(dst, src, n);
            dst += n;
        } else if (bpp == 4) {
            // Separate nibbles in a fixed loop so Cortex-A9 builds can
            // vectorise the two interleaved byte stores.
            for (unsigned i = 0; i < n; ++i) {
                dst[2*i] = src[i] & 15;
                dst[2*i+1] = src[i] >> 4;
            }
            dst += 2*n;
        } else {
            unsigned mask = (1u << bpp) - 1;
            for (unsigned i = 0; i < n; ++i)
                for (unsigned shift = 0; shift < 8; shift += bpp)
                    *dst++ = (src[i] >> shift) & mask;
        }
        remaining -= n;
        addr += n;
        if (addr == end) addr = start;
    }
    vidc_composite(out,cursor_view(),width,height);
    return bpp;
}

static int vidc_vga(uint32_t out[77056])
{
    return !vidc_dram(video_addr[3] & 0x1fffffffu) ? vidc_indexed(out,0) : 0;
}

// For scaled scanout, skip unsampled rows and copy only split rows.
static const uint8_t *vidc_row(uint32_t addr, uint32_t start, uint32_t end,
                               unsigned bytes, uint8_t *scratch)
{
    if (addr >= end) addr = start + (addr - end);
    unsigned copied = 0;
    int dram = vidc_dram(addr);
    const uint8_t *base = (const uint8_t *)(dram ? main_ram : video);
    while (copied < bytes) {
        unsigned off = dram ? addr - RAM : (addr - VRAM) & (2*MIB - 1);
        unsigned n = end - addr;
        if (!dram && n > 2*MIB - off) n = 2*MIB - off;
        const uint8_t *src = base + off;
        if (!copied && n >= bytes) return src;
        if (n > bytes - copied) n = bytes - copied;
        memcpy(scratch + copied,src,n);
        copied += n;
        addr += n;
        if (addr == end) addr = start;
    }
    return scratch;
}

// 768x288 diskmags can use all 256 pens. A fixed centre sample erases
// every stem at x = 6n + 2. Keep the outside pixels of each 6:5 group
// in place, shortening its longest run of equal indices by one pixel.
// Equal centre pixels always belong to a longest run. Otherwise the
// remaining four adjacencies give 16 patterns. Break ties in the order
// 2,3,1,4, so fully detailed groups use the original centre sampling.
static void vidc_overscan_row(uint8_t *dst, const uint8_t *src)
{
    static const uint8_t drop[16] = {
        2,1,2,2,3,3,2,2, 4,1,2,2,3,3,3,2
    };
    for (unsigned i=0; i<128; ++i, src+=6, dst+=5) {
        if (src[2]==src[3]) {
            memcpy(dst,src,3);
            memcpy(dst+3,src+4,2);
            continue;
        }
        unsigned a=src[0], b=src[1], c=src[2], d=src[3], e=src[4], f=src[5];
        unsigned mask=(a==b) | ((b==c)<<1) | ((d==e)<<2) | ((e==f)<<3);
        unsigned skip=drop[mask];
        dst[0]=a;
        dst[1]=skip==1 ? c : b;
        dst[2]=skip<=2 ? d : c;
        dst[3]=skip==4 ? d : e;
        dst[4]=f;
    }
}

// Alternate RISC OS modes use the existing 640x480 indexed transport.
// Return the guest depth. Keep the guest mode, palette, cursor coordinates
// and VRAM untouched. The independent cursor always uses pixel centres.
static int vidc_raster(uint32_t out[77056],unsigned pitch)
{
    unsigned ctrl = display.raw[0xe0], bpp = vidc_depth(ctrl);
    unsigned w = (display.raw[0x84] & 0x3ffe) - (display.raw[0x83] & 0x3ffe);
    unsigned h = (display.raw[0x94] & 0x1fff) - (display.raw[0x93] & 0x1fff);
    if (!ctrl || !(video_ctrl & 0x20) || display.bounds != 15 || !bpp ||
        w < 128 || w > 2048 || h < 96 || h > 2048) return 0;
    unsigned pointer_w=w, pointer_h=h;
    if (pitch) {
        if (bpp!=8 || !((pitch==768 && w==640 && h==480) ||
                          (pitch==384 && w==320 && h==240))) return 0;
        w=pitch;
        h=288;
    }
    unsigned stride = w*bpp/8;
    uint32_t init = video_addr[3] & 0x1fffffffu;
    uint32_t start = video_addr[2], end = vidc_end(init);
    if (w*bpp & 7) return 0;
    if (vidc_dram(init)) {
        if (!vidc_dram_valid(stride*h,init,start,end)) return 0;
    } else if (!vidc_dma_valid(stride*h,init,start,end)) return 0;

    uint8_t r[256], g[256], b[256];
    uint32_t *palette = out + 76800;
    for (unsigned i = 0; i < 256; ++i) {
        if (bpp <= 8) palette[i] = vidc_rgb(display.palette[i]);
        else {
            // VIDC20 component LUTs followed by RGB332 quantisation.
            r[i] = display.palette[i] & 0xe0;
            g[i] = (display.palette[i] >> 11) & 0x1c;
            b[i] = (display.palette[i] >> 22) & 3;
            palette[i] = vidc_rgb332(i);
        }
    }
    struct cursor_view p = cursor_view();
    unsigned pens[4] = {0,253,254,255};
    if (p.shape) {
        for (unsigned i = 1; i < 4; ++i) {
            uint32_t rgb = vidc_rgb(display.raw[0x40 + i*16]);
            if (bpp < 8) palette[pens[i]] = rgb;
            else pens[i] = vidc_nearest(palette,256,rgb);
        }
    }

    uint16_t sx[640];
    for (unsigned x = 0; x < 640; ++x) sx[x] = ((2*x+1)*w)/1280;
    uint8_t scratch[2048*4], *dst = (uint8_t *)out;
    int previous = -1;
    for (int y = 0; y < 480; ++y, dst += 640) {
        int sy = ((2*y+1)*h)/960;
        // Low-line modes often reuse a whole row, including its cursor.
        if (sy == previous) {
            memcpy(dst,dst-640,640);
            continue;
        }
        previous = sy;
        const uint8_t *src = vidc_row(init + sy*stride,start,end,stride,scratch);
        if (bpp == 8 && w == 768 && h == 288) {
            vidc_overscan_row(dst,src);
        } else if (bpp == 8 && w == 800) {
            // UniBoot's 800x600 mode. Each five source pixels contribute
            // two adjacent pairs, avoiding a gather per destination pixel.
            for (unsigned x = 0; x < 640; x += 4, src += 5) {
                memcpy(dst+x,src,2);
                memcpy(dst+x+2,src+3,2);
            }
        } else if (bpp == 8 && w == 640) {
            memcpy(dst,src,640);
        } else if (bpp == 8 && w == 320) {
            for (unsigned x = 0; x < 320; ++x)
                dst[2*x] = dst[2*x+1] = src[x];
        } else if (bpp == 8) {
            for (unsigned x = 0; x < 640; ++x) dst[x] = src[sx[x]];
        } else if (bpp < 8) {
            unsigned mask = (1u << bpp) - 1;
            for (unsigned x = 0; x < 640; ++x) {
                unsigned bit = sx[x]*bpp;
                dst[x] = (src[bit/8] >> (bit & 7)) & mask;
            }
        } else if (bpp == 16) {
            // VIDC20 uses overlapping component indices [7:0], [11:4], [15:8].
            for (unsigned x = 0; x < 640; ++x) {
                const uint8_t *v = src + 2*sx[x];
                dst[x] = r[v[0]] | g[(v[0] >> 4) | ((v[1] & 15) << 4)] | b[v[1]];
            }
        } else if (w == 240) {
            // 240 -> 640 at 32 bpp. Centre sampling maps three source
            // pixels to AAAB BCCC. Convert each RGBx pixel just once.
            uint32_t *pair = out + y*160;
            for (unsigned i = 0; i < 80; ++i, src += 12, pair += 2) {
                unsigned x0 = r[src[0]] | g[src[1]] | b[src[2]];
                unsigned x1 = r[src[4]] | g[src[5]] | b[src[6]];
                unsigned x2 = r[src[8]] | g[src[9]] | b[src[10]];
                pair[0] = x0 * 0x010101u | (x1 << 24);
                pair[1] = x1 | x2 * 0x01010100u;
            }
        } else {
            for (unsigned x = 0; x < 640; ++x) {
                const uint8_t *v = src + 4*sx[x];
                dst[x] = r[v[0]] | g[v[1]] | b[v[2]];
            }
        }
        if (!pitch && p.shape && sy >= p.y && sy - p.y < p.height) {
            const uint8_t *shape = p.shape + 8*(sy - p.y);
            for (unsigned x = 0; x < 640; ++x) {
                unsigned dx = sx[x] - p.x;
                if (dx >= 32) continue;
                unsigned pen = (shape[dx/4] >> (2*(dx & 3))) & 3;
                if (pen) dst[x] = pens[pen];
            }
        }
    }
    // Keep the independent pointer in the coordinate space programmed
    // by the guest. The override applies only to the image plane.
    if (pitch && p.shape) {
        for (unsigned y=0;y<480;y++) {
            int line=(int)(((2*y+1)*pointer_h)/960)-p.y;
            if (line<0 || line>=p.height) continue;
            const uint8_t *shape=p.shape+8*line;
            for (unsigned x=0;x<640;x++) {
                unsigned dx=((2*x+1)*pointer_w)/1280-p.x;
                if (dx>=32) continue;
                unsigned idx=(shape[dx/4]>>(2*(dx&3)))&3;
                if (idx) ((uint8_t *)out)[640*y+x]=pens[idx];
            }
        }
    }
    return bpp;
}
static int vidc_scaled(uint32_t out[77056])
{
    return vidc_raster(out,0);

}

static int vidc_scaled_selftest(uint32_t out[77056])
{
    uint8_t *src = (uint8_t *)video, *dst = (uint8_t *)out;
    display.bounds = 15;
    video_ctrl = 0x78;
    cursor.addr = 0;
    display.raw[0x83] = 128; display.raw[0x84] = 128+800;
    display.raw[0x93] = 33; display.raw[0x94] = 33+600;
    display.raw[0xe0] = 0xe0001474;
    // Both the DMA ring and physical VRAM wrap inside the first row.
    video_addr[2] = VRAM + 2*MIB - 32;
    video_addr[3] = video_addr[2] + 800*600 - 16;
    video_addr[1] = video_addr[2] + 800*600 - 2048;
    for (unsigned i = 0; i < 800*600; ++i) {
        unsigned off = (i + 800*600 - 16) % (800*600);
        src[(off - 32) & (2*MIB-1)] = i*17 + i/800;
    }
    display.palette[36] = 0x563412;
    if (vidc_vga(out) || vidc_frame(out) || vidc_scaled(out) != 8 ||
        out[76800+36] != 0x123456) return 1;
    for (unsigned i = 0; i < 640*480; ++i) {
        unsigned x = i%640, y = i/640;
        unsigned sx = x + (x+2)/4, sy = y + (y+2)/4;
        if (dst[i] != (uint8_t)((sy*800 + sx)*17 + sy)) return 1;
    }
    video_addr[1] -= 16;
    if (vidc_scaled(out)) return 1;
    video_addr[2] = video_addr[3] = VRAM;
    video_addr[1] = VRAM + 2*MIB - 2048;

    // At 1024x768, five output samples span eight source pixels.
    display.raw[0x84] = 128+1024; display.raw[0x94] = 33+768;
    for (unsigned i = 0; i < 1024*768; ++i) src[i] = (i ^ (i/1024));
    if (vidc_scaled(out) != 8) return 1;
    static const unsigned offsets[] = {0,2,4,5,7};
    for (unsigned i = 0; i < 640*480; ++i) {
        unsigned x = i%640, y = i/640;
        unsigned sx = (x/5)*8 + offsets[x%5], sy = (y/5)*8 + offsets[y%5];
        if (dst[i] != (uint8_t)(sx ^ sy)) return 1;
    }

    // Packed 4bpp, cursor origin (-1,-1) and a transparent neighbour.
    display.raw[0xe0] = 0xe0001454;
    cursor.addr = RAM + 0x3800;
    display.raw[0x86] = 127;
    display.raw[0x96] = 32; display.raw[0x97] = 34;
    display.raw[0x50] = 0x500000ff;
    uint8_t *shape = (uint8_t *)main_ram + 0x3800;
    memset(shape,0,16);
    shape[8] = 4;
    src[0] = 0x12; src[1] = 0xab;
    if (vidc_scaled(out) != 4 || dst[0] != 253 || out[76800+253] != 0xff0000 ||
        dst[1] != 11 || src[0] != 0x12) return 1;
    cursor.addr = 0;
    display.raw[0x84] = 128+640; display.raw[0x94] = 33+256;
    display.raw[0xe0] = 0xe0001474;
    if (vidc_scaled(out) != 8 || dst[0] != 0x12 || dst[640] != 0x12) return 1;
    display.raw[0x94] = 33+480;
    display.raw[0xe0] = 0xe0001494;
    display.palette[0x12] = 0xe0; display.palette[0xb1] = 0x8000;
    display.palette[0xab] = 0x800000;
    if (vidc_scaled(out) != 16 || dst[0] != 0xf2 || out[76800+255] != 0xffffff) return 1;
    display.raw[0xe0] = 0xe00014d4;
    src[1] = 0xb1; src[2] = 0xab; src[3] = 0xff;
    if (vidc_scaled(out) != 32 || dst[0] != 0xf2) return 1;
    video_ctrl = 0;
    if (vidc_scaled(out)) return 1;
    video_ctrl = 0x78;
    display.raw[0x84] = 128+2048;
    if (vidc_scaled(out)) return 1;
    display.raw[0x84] = 126;
    return vidc_scaled(out) != 0;
}

// Exercise both wrap points and all 256 palette entries. Leave a synthetic
// RGB332 colour chart for the RTL scanout test, independent of any OS ROM.
static int vidc_vga_selftest(void)
{
    uint32_t out[77056];
    if (vidc_scaled_selftest(out)) return 1;
    uint8_t *src = (uint8_t *)video, *pixels = (uint8_t *)out;
    display.bounds = 15;
    display.raw[0x83] = 128; display.raw[0x84] = 768;
    display.raw[0x93] = 33; display.raw[0x94] = 513;
    display.raw[0xe0] = 0xe0001474;
    video_ctrl = 0x78;
    cursor.addr = 0;
    video_addr[2] = video_addr[3] = VRAM;
    video_addr[1] = VRAM + 640*480 - 2048;
    display.raw[0x94]--;
    if (vidc_vga(out)) return 1;
    display.raw[0x94]++;
    video_addr[1] -= 16;
    if (vidc_vga(out)) return 1;
    video_addr[1] += 16;
    video_addr[3] = VRAM + 640*480 - 16;
    src[640*480-1] = 72; src[0] = 73;
    if (vidc_vga(out) != 8 || pixels[15] != 72 || pixels[16] != 73) return 1;
    video_addr[2] = video_addr[3] = VRAM + 2*MIB - 16;
    video_addr[1] = video_addr[2] + 640*480 - 2048;
    src[2*MIB-1] = 74;
    if (vidc_vga(out) != 8 || pixels[15] != 74 || pixels[16] != 73) return 1;

    video_addr[2] = video_addr[3] = VRAM;
    video_addr[1] = VRAM + 640*480 - 2048;
    for (unsigned i = 0; i < 256; ++i) {
        unsigned r = (i >> 5)*255/7, g = ((i >> 2) & 7)*255/7, b = (i & 3)*85;
        display.palette[i] = r | (g << 8) | (b << 16);
    }
    for (unsigned y = 0; y < 480; ++y)
        for (unsigned x = 0; x < 640; ++x)
            src[y*640+x] = (y/30)*16 + x/40;
    cursor.addr = RAM + 0x3800;
    display.raw[0x86] = 127; // clip left and bottom
    display.raw[0x96] = 512; display.raw[0x97] = 514;
    display.raw[0x50] = 0x500000fe;
    display.raw[0x60] = 0x6000ff00;
    display.raw[0x70] = 0x70ff0000;
    uint8_t *shape = (uint8_t *)main_ram + 0x3800;
    memset(shape, 0, 16);
    shape[0] = 0xe7;
    if (vidc_vga(out) != 8 || pixels[479*640] != 224 || pixels[479*640+1] != 28 ||
        pixels[479*640+2] != 3 || pixels[479*640+3] != 240 ||
        src[479*640] != 240) return 1;
    cursor.addr = 0;
    if (vidc_vga(out) != 8 || memcmp(src, pixels, 640*480)) return 1;
    for (unsigned i = 0; i < 256; ++i) {
        unsigned expected = ((i >> 5)*255/7 << 16) | (((i >> 2) & 7)*255/7 << 8) | ((i & 3)*85);
        if (out[76800+i] != expected) return 1;
    }
    return 0;
}
