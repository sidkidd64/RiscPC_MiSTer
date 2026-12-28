// SPDX-License-Identifier: GPL-2.0-only
// Icebird reset tracer. Only use trusted ROMs. No host SWI passthrough.
#define _FILE_OFFSET_BITS 64
#include <stdarg.h>
#include <strings.h>
#include <time.h>
#include "rpcemu.h"
#include "arm.h"
#include "arm_common.h"
#include "cp15.h"
#include "mem.h"

#define MIB (1024u * 1024u)
// RPCEmu decodes the first 16 MiB as ROM with address bit 23 ignored.
// Back both halves because getpccache is indexed by the absolute PC.
#define ROM_WINDOW (2u * ROMSIZE)
#define RAM 0x10000000u
#define VRAM 0x02000000u
static uint32_t *image, *main_ram, *video;
// Two 128 MiB SIMMs exhaust the 29-bit physical address space above RAM.
// Select once at cold boot, before exposing any host pointers to the guest.
#define RPC_RAM_MAX (256u * MIB)
#ifdef ICEBIRD_HDMI
static unsigned rpc_ram_bytes = 128u * MIB;
static int rpc_select_ram(const char *setting)
{
    if (main_ram) return 0;
    if (!setting || !strcmp(setting,"128")) rpc_ram_bytes = 128u * MIB;
    else if (!strcmp(setting,"256")) rpc_ram_bytes = RPC_RAM_MAX;
    else return 0;
    return 1;
}
#else
#define rpc_ram_bytes (128u * MIB)
#endif
static unsigned long long gap_reads;
#ifdef ICEBIRD_HDMI
#include "rpc_cpu.h"
const uint32_t *rpc_rom_base;
uint32_t rpc_rom_bytes;
#define RPC_LOOPS78 1
#define RPC_PATH79 1
volatile struct rpc_count79 rpc_counts79 __attribute__((aligned(8)));
unsigned rpc_profile79;
#define RPC_PATH80 1
struct rpc_trace_stats80 rpc_trace80;
#ifdef RPC_V81
unsigned rpc_indexed81,rpc_wide81,rpc_bad_length81;
unsigned rpc_return81[6];
#endif
unsigned rpc_profile80;
unsigned rpc_joins79, rpc_products79, rpc_calls79;
uint32_t rpc_loops78, rpc_loads78, rpc_branches78;
// Fixed for this process. Query only when compiling a block, never
// while following a link. The control image retains the old chain too.
int rpc_edges77(void)
{
#ifdef RPC_CHAIN76
    return 0;
#else
    static int enabled=-1;
    if (enabled<0) {
        const char *base=getenv("RISCPC_BASE77"), *opt=getenv("RISCPC_JIT77");
        enabled=!(base && !strcmp(base,"1")) && !(opt && !strcmp(opt,"0"));
    }
    return enabled;
#endif
}
struct rpc_probe_state rpc_probe;
uintptr_t rpc_probe_base;
uint16_t rpc_probe_grants[RPC_PROBE_BYTES/64];
struct rpc_batch rpc_batch = { .trace = 1 };
#define current (rpc_batch.fetch_pc)
#define last_op (rpc_batch.fetch_op)
#define steps (rpc_batch.completed + rpc_batch.done)
#else
static unsigned long long steps;
static unsigned current, last_op;
#endif
static unsigned irq_entries, irq_fetch_logged;
static unsigned wimp_init, wimp_poll, wimp_idle;
static unsigned fpa_traps, fpa_pending, fpa_resume, fpa_mode;
static int watch_fpa;
static unsigned swi_entries, swi_pending, first_swi_resume, first_swi_mode;
static int watch_first_swi;
#ifdef ICEBIRD_HDMI
static int rpc_multisync;
#endif
static uintptr_t slow[1u << 20];
uintptr_t *vraddrl = slow, *vwaddrl = slow;
int mmu, memmode, debugger_hook_active;

// VIDC20 write port. The data word, not the address, selects the register.
static struct {
    uint32_t palette[256], raw[256];
    unsigned index, bounds;
    unsigned long long writes, colours, controls;
} display;

// Video address latches and a frame-level cursor DMA model.
static uint32_t video_addr[4];
#ifdef ICEBIRD_HDMI
static uint32_t vidinit_changes84;
#endif
static uint8_t video_ctrl;
static struct {
    uint32_t addr, init;
    unsigned accesses, reloads;
} cursor;

// Optional one-shot CLI automation. The guest still handles each IRQ and SWI.
static const uint8_t desktop_keys[] = {0x23,0x24,0x1b,0x42,0x2c,0x44,0x4d,0x5a};
enum { DESKTOP_BYTES = 3 * sizeof desktop_keys, RETURN_MAKE = DESKTOP_BYTES - 3 };
static struct {
    unsigned enabled, matches, cancelled, pending, consumed;
    unsigned long long started, next;
    unsigned cli, wait_sync, errors;
} desktop;

// VIDC20 pointer data is independent of the indexed framebuffer. Use the
// frame address without issuing guest reads or advancing any DMA register.
struct cursor_view {
    const uint8_t *shape;
    int x, y, height;
};

static struct cursor_view cursor_view(void)
{
    struct cursor_view v = {0};
    if (!(video_ctrl & 0x20) || !cursor.addr || !display.raw[0x86] ||
        !display.raw[0x96] || !display.raw[0x97]) return v;
    v.x = (int)(display.raw[0x86] & 0x3fff) - (int)(display.raw[0x83] & 0x3ffe);
    int top = display.raw[0x96] & 0x1fff;
    v.y = top - (int)(display.raw[0x93] & 0x1fff);
    v.height = (int)(display.raw[0x97] & 0x1fff) - top;
    if (v.height <= 1) return v;
    unsigned size = 8u * v.height;
    uint32_t a = cursor.addr;
    if (a - RAM <= rpc_ram_bytes - size)
        v.shape = (const uint8_t *)main_ram + (a - RAM);
    else if (a - VRAM < 16*MIB) {
        unsigned offset = (a - VRAM) & (2*MIB - 1);
        if (offset <= 2*MIB - size) v.shape = (const uint8_t *)video + offset;
    }
    if (!v.shape) fprintf(stderr, "BMP cursor skipped addr=%08x bytes=%u\n", a, size);
    return v;
}

static unsigned draw_cursor_row(struct cursor_view v, uint8_t *row, unsigned w, int y)
{
    int line = y - v.y;
    if (!v.shape || line < 0 || line >= v.height) return 0;
    const uint8_t *src = v.shape + 8*line;
    unsigned pixels = 0;
    for (int x = 0; x < 32; ++x) {
        unsigned dest = (unsigned)(x + v.x);
        unsigned colour = (src[x/4] >> (2*(x%4))) & 3;
        if (!colour || dest >= w) continue;
        uint32_t rgb = display.raw[0x40 + 0x10*colour];
        row[3*dest] = rgb >> 16;
        row[3*dest+1] = rgb >> 8;
        row[3*dest+2] = rgb;
        ++pixels;
    }
    return pixels;
}

// Diagnostic snapshot of linear indexed VRAM, independent of DMA timing.
static void preview(const char *path)
{
    unsigned ctrl = display.raw[0xe0], format = (ctrl >> 5) & 7;
    fprintf(stderr, "VIDC20 CTRL=%08x VIDCR=%02x INIT=%08x START=%08x END=%08x\n",
            ctrl, (unsigned)video_ctrl, video_addr[3], video_addr[2], video_addr[1]);
    if (!path || !*path) return;
    unsigned w = (display.raw[0x84] & 0x3ffe) - (display.raw[0x83] & 0x3ffe);
    unsigned h = (display.raw[0x94] & 0x1fff) - (display.raw[0x93] & 0x1fff);
    unsigned bpp = 1u << format, init = video_addr[3] & 0x1fffffffu;
    unsigned offset = init & (2 * MIB - 1);
    unsigned end = (video_addr[1] & 0xffffff) + 2048;
    if (!ctrl || display.bounds != 15 || !w || w > 2048 || !h || h > 2048 ||
        format > 3 || (w * bpp) % 8 || init - VRAM >= 16 * MIB ||
        offset + w*h*bpp/8 > 2*MIB || (init & 0xffffff) + w*h*bpp/8 > end) {
        fprintf(stderr, "BMP skipped: need linear indexed VRAM with valid bounds\n");
        return;
    }
    unsigned stride = (3*w + 3) & ~3u, size = 54 + stride*h;
    uint8_t header[54] = {'B','M',[10]=54,[14]=40,[26]=1,[28]=24};
    // Like the guest memory helpers, this targets little-endian hosts.
    memcpy(header+2, &size, 4);
    memcpy(header+18, &w, 4);
    memcpy(header+22, &h, 4);
    FILE *f = fopen(path, "wbx");
    if (!f) { perror("BMP create"); return; }
    int ok = fwrite(header, 1, 54, f) == 54;
    const unsigned char *src = (const unsigned char *)video + offset;
    const char *mono = getenv("ICEBIRD_MONO");
    int raw = bpp == 1 && mono && !strcmp(mono, "1");
    struct cursor_view pointer = raw ? (struct cursor_view){0} : cursor_view();
    unsigned nonzero_idx = 0, lit = 0, pointer_pixels = 0;
    uint8_t row[3*2048] = {0};
    for (unsigned y = h; ok && y--;) {
        for (unsigned x = 0; x < w; ++x) {
            unsigned bit = (y*w+x)*bpp;
            unsigned idx = (src[bit/8] >> (bit%8)) & ((1u << bpp)-1);
            uint32_t rgb = display.palette[idx] & 0xffffffu;
            nonzero_idx += idx != 0;
            lit += rgb != 0;
            if (raw) rgb = idx ? 0xffffffu : 0;
            row[3*x] = rgb >> 16;
            row[3*x+1] = rgb >> 8;
            row[3*x+2] = rgb;
        }
        if (pointer.shape) pointer_pixels += draw_cursor_row(pointer, row, w, (int)y);
        ok = fwrite(row, 1, stride, f) == stride;
    }
    if (fclose(f) || !ok) fprintf(stderr, "BMP incomplete: %s\n", path);
    else {
        fprintf(stderr, "BMP preview %ux%u %ubpp path=%s\n", w,h,bpp,path);
        fprintf(stderr, "BMP source_bytes=%u nonzero_indices=%u palette_lit=%u pal0=%06x pal1=%06x mono=%d\n",
                w*h*bpp/8, nonzero_idx, lit, display.palette[0] & 0xffffffu,
                display.palette[1] & 0xffffffu, raw);
        if (pointer.shape)
            fprintf(stderr, "BMP cursor addr=%08x x=%d y=%d height=%d pixels=%u\n",
                    cursor.addr, pointer.x, pointer.y, pointer.height, pointer_pixels);
    }
}

// Checkpoints are opt-in. The final stop always keeps the original filename.
static void checkpoint(const char *label)
{
    const char *enabled = getenv("ICEBIRD_SHOTS");
    const char *base = getenv("ICEBIRD_BMP");
    if (!enabled || strcmp(enabled, "1") || !base || !*base) return;
    char path[4096];
    size_t n = strlen(base);
    if (n <= 4 || n >= sizeof path || strcmp(base + n - 4, ".bmp")) {
        fprintf(stderr, "BMP checkpoint skipped (expected a .bmp path)\n");
        return;
    }
    char mark[16];
    if (!label) {
        snprintf(mark, sizeof mark, "%uM", (unsigned)(steps/1000000));
        label = mark;
    }
    int len = snprintf(path, sizeof path, "%.*s-%s.bmp", (int)(n-4), base, label);
    if (len < 0 || (size_t)len >= sizeof path) {
        fprintf(stderr, "BMP checkpoint skipped (path too long)\n");
        return;
    }
    fprintf(stderr, "BMP checkpoint steps=%llu\n", steps);
    preview(path);
}

static int boot_layout(void)
{
    return display.raw[0xe0] && !(display.raw[0xe0] & 0xe0) && display.bounds == 15 &&
           (display.raw[0x84] & 0x3ffe) - (display.raw[0x83] & 0x3ffe) == 640 &&
           (display.raw[0x94] & 0x1fff) - (display.raw[0x93] & 0x1fff) == 256 &&
           (video_addr[3] & 0x1fffffffu) == VRAM;
}

// Recognise the v0.0.34 Supervisor screen, not a particular ROM address.
// In this mode one byte represents an 8-pixel row of a character.
#ifdef ICEBIRD_HDMI
static int vga_prompt(void);
#endif
static int supervisor_prompt(void)
{
    if (!boot_layout()) {
#ifdef ICEBIRD_HDMI
        return vga_prompt();
#else
        return 0;
#endif
    }
    const uint8_t *src = (const uint8_t *)video;
    static const uint8_t star[8] = {0,0x18,0x7e,0x3c,0x7e,0x18,0,0};
    for (unsigned y = 0; y < 8; ++y) {
        const uint8_t *row = src + (56+y)*80;
        if (row[0] != star[y]) return 0;
        for (unsigned x = 1; x < 80; ++x)
            if (row[x]) return 0;
    }
    for (unsigned x = 0; x < 80; ++x) {
        unsigned ink = 0;
        for (unsigned y = 40; y < 48; ++y) ink |= src[y*80+x];
        if ((ink != 0) != (x < 10)) return 0;
    }
    return 1;
}

static void video_summary(void)
{
    if (!display.writes) return;
    fprintf(stderr, "VIDC20 writes=%llu colours=%llu next=%u\n",
            display.writes, display.colours, display.index);
    if ((display.raw[0x82] && display.raw[0x85]) &&
        (display.raw[0x92] && display.raw[0x95])) {
        unsigned left = display.raw[0x82] & 0x3ffe, right = display.raw[0x85] & 0x3ffe;
        unsigned top = display.raw[0x92] & 0x1fff, bottom = display.raw[0x95] & 0x1fff;
        if (right > left && bottom > top)
            fprintf(stderr, "VIDC20 border window=%ux%u colour=%06x\n",
                    right-left, bottom-top, display.raw[0x40] & 0xffffff);
    }
    if (display.bounds == 15) {
        unsigned x0 = display.raw[0x83] & 0x3ffe, x1 = display.raw[0x84] & 0x3ffe;
        unsigned y0 = display.raw[0x93] & 0x1fff, y1 = display.raw[0x94] & 0x1fff;
        if (x1 > x0 && y1 > y0)
            fprintf(stderr, "VIDC20 display window=%ux%u\n", x1-x0, y1-y0);
        else
            fprintf(stderr, "VIDC20 no active window H=%u..%u V=%u..%u\n", x0,x1,y0,y1);
    }
}

// Block transfers can access up to 16 words per instruction.
static unsigned long long empty_reads, empty_writes, vram_writes, zero_stores;
// One bit per physical VRAM byte. Mirrors share the same coverage.
static uint8_t touched[2 * MIB / 8];
static unsigned byte_stores, last_store_pc;
#ifdef ICEBIRD_HDMI
// One byte per physical 1 KiB page. Both byte and aligned word stores
// always touch exactly one page, even through a VRAM mirror.
static uint8_t vram_dirty[2 * MIB / 1024];
static struct {
    unsigned enabled, low, high, bytes;
    unsigned long long words;
} pitch_trace = { .low=2*MIB };
#endif
// Fast stores have already resolved the aligned VRAM offset. Keep the
// counters and coverage shared, while letting the compiler fold the masks
// for the two constant widths without remapping a synthetic address.
static inline __attribute__((always_inline))
void record_vram_offset(unsigned off,uint32_t value,unsigned width,uint32_t pc)
{
#ifdef ICEBIRD_HDMI
    vram_dirty[off >> 10] = 1;
    if (pitch_trace.enabled) {
        if (off<pitch_trace.low) pitch_trace.low=off;
        if (off+width>pitch_trace.high) pitch_trace.high=off+width;
        pitch_trace.words+=width==4;
        pitch_trace.bytes+=width==1;
    }
#endif
    touched[off >> 3] |= ((1u << width) - 1) << (off & 7);
    ++vram_writes;
#ifdef RPC_CHAIN77
    zero_stores += value == 0;
#else
    if (!value) ++zero_stores;
#endif
    byte_stores += width == 1;
    last_store_pc = pc;
}
static void record_vram(uint32_t a, uint32_t value, unsigned width, uint32_t pc)
{
    if (a - VRAM >= 16 * MIB) return;
    unsigned off = (a - VRAM) & (2 * MIB - 1);
    if (width == 4) off &= ~3u;
    record_vram_offset(off,value,width,pc);
}
static void track_vram(uint32_t a, uint32_t value, unsigned width)
{
    record_vram(a,value,width,current);
}

static void vram_summary(void)
{
    if (!vram_writes) return;
    unsigned first = 0, last = 0;
    unsigned lo = 2 * MIB, hi = 0, count = 0, nonzero = 0;
    const unsigned char *bytes = (const unsigned char *)video;
    for (unsigned i = 0; i < 2 * MIB; ++i) {
        if (!(touched[i >> 3] & (1u << (i & 7)))) continue;
        if (!count) lo = i;
        hi = i;
        count++;
        if (bytes[i]) {
            if (!nonzero) first = i;
            last = i;
            ++nonzero;
        }
    }
    fprintf(stderr, "VRAM range=%08x..%08x unique_bytes=%u nonzero_bytes=%u\n",
            VRAM + lo, VRAM + hi, count, nonzero);
    if (nonzero) fprintf(stderr, "VRAM nonzero first=%08x last=%08x\n", VRAM+first, VRAM+last);
    fprintf(stderr, "VRAM W32=%llu W8=%u zero_stores=%llu last_pc=%08x\n",
            vram_writes - byte_stores, byte_stores, zero_stores, last_store_pc);
}
static unsigned ram_words, ram_w8, ram_last, ram_pc;
static unsigned long long ram_w32;
#ifndef ICEBIRD_HDMI
static unsigned long long ram_zero32;
#endif
#ifdef ICEBIRD_HDMI
// ARM small pages can assign a different AP to every 1 KiB quarter.
// Tag successful translations by access type and privilege. Cache a pointer
// into the current backing store, never an opcode or a device register.
// User and privileged handlers frequently touch the very same VA.
// Keep their successful translations in separate banks. Neither a
// permission change nor a code watch may leave a stale grant in either.
static struct mapping grants[2][RPC_ROWS][RPC_GRANTS] __attribute__((aligned(8)));
struct mapping (*mappings)[RPC_GRANTS] = grants[0];
// Physical addresses are only needed on the slow path. Keep each
// interpreter entry to a tag and a pointer (8 bytes on Cortex-A9).
static uint32_t mapped_pa[2][RPC_ROWS][RPC_GRANTS];
static uint8_t table_used[(RPC_RAM_MAX + 2*MIB) / 1024];
#ifdef RPC_WATCH83
// Bit 0 marks a translation table. Bit 1 makes a 1 KiB physical VRAM
// quarter ineligible for every existing fast pixel/STM store. Each of
// the eight mirrors maps to the same entry. No extra per-pixel check.
enum { RPC_VIDEO_WATCH83=2 };
static struct rpc_watch *watched[(RPC_RAM_MAX + 2*MIB) / 1024];
#else
static struct rpc_watch *watched[RPC_RAM_MAX / 1024];
#endif
static int watch_ram;

#ifdef RPC_V83
int rpc_video_backing83(const uint32_t *base)
{
    uintptr_t offset=(uintptr_t)base-(uintptr_t)video;
    return video && offset<2*MIB && !(offset&1023);
}
#endif

static void revoke_writes(uint32_t pa)
{
    for (unsigned bank=0;bank<2;bank++)
        for (unsigned i=0;i<RPC_GRANTS;i++) {
            if (mapped_pa[bank][2][i]==(pa&~1023u))
                grants[bank][2][i].tag |= RPC_TRACKED;
            if (rpc_stream_active && mapped_pa[bank][RPC_WRITE_WAY][i]==(pa&~1023u))
                grants[bank][RPC_WRITE_WAY][i].tag=0;
        }
}

// Arm only after loading a guest. Synthetic setups which modify RAM from
// the host directly use byte comparisons unless they explicitly opt in.
void rpc_watch_code(struct rpc_watch *w,const uint32_t *base,const uint32_t **trusted)
{
    uintptr_t offset=(uintptr_t)base-(uintptr_t)main_ram;
    if (!watch_ram) return;
    unsigned page;
#ifdef RPC_WATCH83
    if (offset>=rpc_ram_bytes && rpc_stream_active && rpc_video_backing83(base)) {
        page=(RPC_RAM_MAX+((uintptr_t)base-(uintptr_t)video))>>10;
        if (table_used[page]!=RPC_VIDEO_WATCH83) {
            // Remember the compiled backing only. Keep comparing every
            // instruction until a *sampled* retry qualifies the page.
            w->trusted=trusted;
            w->revoked=base;
            return;
        }
    } else
#endif
    {
        if (offset>=rpc_ram_bytes || (offset&1023)) return;
        page=offset>>10;
        if (table_used[page]) return;
        if (!watched[page]) revoke_writes(RAM+offset);
    }
    struct rpc_watch **head=watched+page;
    w->trusted=trusted;
    w->prev=head;
    w->next=*head;
    w->regions=w->covered=UINT32_MAX;
    w->burst=(uint32_t)rpc_batch.completed;
    if (*head) (*head)->prev=&w->next;
    *head=w;
    *trusted=base;
    ++rpc_batch.watches;
}

#ifdef RPC_WATCH83
// Between native chains only. No page walk, no new permission. All VRAM
// write grants are already tracked. Live DMA reads VRAM but cannot alter
// guest bytes. A scanout page can lose this protection on its first store.
int rpc_arm_video83(struct rpc_watch *w,const uint32_t **trusted,const uint32_t *base,
                    const uint32_t *copy,unsigned pc,unsigned n)
{
    const struct mapping *m=rpc_entry(pc,0);
    if (!rpc_stream_active || !watch_ram || !rpc_video_backing83(base) ||
        m->tag!=rpc_tag(pc) || m->base!=base ||
        !rpc_rearm_snapshot(w,trusted,base,copy,(pc>>2)&255,n,0)) return 0;
    unsigned page=(RPC_RAM_MAX+((uintptr_t)base-(uintptr_t)video))>>10;
    if (table_used[page]&1u) return 0;
    table_used[page]=RPC_VIDEO_WATCH83;
    rpc_watch_code(w,base,trusted);
    w->retry=0;
    return *trusted!=NULL;
}
#endif

#ifndef RPC_NO_READ89
// Only queried by the low-resolution read helper, after native misses.
// Shared across banks: the full tag carries privilege. Bump an epoch
// instead of clearing another array on every desktop TLB invalidation.
static struct rpc_spare89 {
    uint32_t tag, pa, epoch, uses;
} rpc_spares89[RPC_GRANTS];
static uint32_t rpc_epoch89;
#endif

static void invalidate_mappings(void)
{
    pccache = UINT32_MAX;
    memset(grants, 0, sizeof grants);
#ifndef RPC_NO_READ89
    if (!++rpc_epoch89) memset(rpc_spares89,0,sizeof rpc_spares89);
#endif
}

unsigned rpc_stream_active, rpc_stream_stm, rpc_stream_exits[8], rpc_stream_empty[4];
unsigned rpc_stream_load, rpc_stream_hits;
void rpc_stream_mode(unsigned on)
{
    on=!!on;
    if (rpc_stream_active==on) return;
    // At an arm_exec boundary. No stale code, watches or read grants
    // can survive a policy change. Keep all guest and device state.
    rpc_reset_translations();
#ifdef RPC_WATCH83
    // Drop even pages whose last block was evicted. Keep table markers.
    for (unsigned i=RPC_RAM_MAX>>10;i<sizeof table_used;i++) table_used[i]&=1u;
#endif
    invalidate_mappings();
    const char *opt=on ? getenv("RISCPC_STREAM_STM") : NULL;
    rpc_stream_stm=on && (!opt || strcmp(opt,"0"));
    opt=on ? getenv("RISCPC_STREAM_LOAD") : NULL;
    rpc_stream_load=on && (!opt || strcmp(opt,"0"));
    rpc_stream_active=on;
}

// Only writable, physically backed pages. All eight VRAM aliases share a tag.
static unsigned backing_page(uint32_t pa)
{
    return (pa >= RAM ? pa - RAM : RPC_RAM_MAX + (pa & (2*MIB-1))) >> 10;
}

// A successful write grant already proves access for this privilege. The
// native emitter must still reject tracked pages. In the decoded and scalar
// paths we can account for an entire SA-110 STM in one operation. Callers
// check the list, address span, and writeback order before entering here.
static inline uint32_t rpc_vram_grant(uint32_t addr)
{
    struct mapping *m=rpc_entry(addr,2);
    if (m->tag!=(rpc_tag(addr)|RPC_TRACKED) || rpc_batch.reference) return 0;
    uint32_t pa=mapped_pa[memmode][2][m-mappings[2]];
    if (pa-VRAM>=16*MIB || table_used[backing_page(pa)]) return 0;
    return pa|(addr&1023);
}
int rpc_vram_write(uint32_t addr, uint32_t value, unsigned byte, uint32_t pc)
{
    uint32_t pa=rpc_vram_grant(addr);
    if (!pa) return 0;
    unsigned off=pa&(2*MIB-1);
    if (byte) {
        value=(uint8_t)value;
        ((uint8_t *)video)[off]=value;
    } else video[off>>2]=value;
    record_vram(pa,value,byte ? 1 : 4,pc);
    return 1;
}
// Called directly by an A32 STR[B] stub with the CURRENT backing of a
// matched tracked write grant. No translation, device callback or guest
// state change here. Reject tracked RAM, ROM, aliases of MMU descriptors
// and any backing outside the live 2 MiB VRAM allocation. The emitter
// separately rules out the executing code page before making this call.
// One grant describes a full aligned 1 KiB quarter, even on a mirror.
__attribute__((noipa,used))
unsigned rpc_pixel_write(uint32_t *page,uint32_t va,uint32_t value,uint32_t site)
{
    uintptr_t offset=(uintptr_t)page-(uintptr_t)video;
#ifdef RPC_CHAIN77
    if (offset>=2*MIB || (offset&1023) ||
        table_used[(RPC_RAM_MAX+offset)>>10]) return 0;
    unsigned byte=site&1u;
    unsigned off=(unsigned)offset+(va&(byte ? 1023u:1020u));
    if (byte) {
        value=(uint8_t)value;
        ((uint8_t *)video)[off]=value;
    } else video[off>>2]=value;
    record_vram(VRAM+off,value,byte ? 1:4,site&~3u);
#else
    // The limit is a multiple of 1 KiB. Combine the two page checks:
    // any misalignment becomes a high bit of the rotated index.
    uintptr_t index=(offset>>10)|(offset<<(8*sizeof(offset)-10));
    if (index>=(2*MIB>>10) || table_used[(RPC_RAM_MAX>>10)+index]) return 0;
    if (site&1u) {
        unsigned off=(unsigned)offset+(va&1023u);
        value=(uint8_t)value;
        ((uint8_t *)video)[off]=value;
        record_vram_offset(off,value,1,site&~3u);
    } else {
        unsigned off=(unsigned)offset+(va&1020u);
        video[off>>2]=value;
        record_vram_offset(off,value,4,site&~3u);
    }
#endif
    ++rpc_batch.native_vram;
    return 1;
}
static unsigned vram_batches;
// A single aligned VRAM quarter is already granted. Both the
// scalar path and the in-chain helper keep identical pitch, dirty,
// coverage and 64-bit write accounting, even on mirrored pages.
static inline __attribute__((always_inline))
void rpc_stm_words(unsigned off,unsigned mask,unsigned bytes,uint32_t pc)
{
    uint32_t *dst=video+(off>>2);
    unsigned zeros=0;
    while (mask) {
        uint32_t word=arm.reg[__builtin_ctz(mask)];
        *dst++=word;
        zeros+=word==0;
        mask&=mask-1;
    }
    vram_dirty[off>>10]=1;
    if (pitch_trace.enabled) {
        if (off<pitch_trace.low) pitch_trace.low=off;
        if (off+bytes>pitch_trace.high) pitch_trace.high=off+bytes;
        pitch_trace.words+=bytes>>2;
    }
    // At most eight coverage bytes. Partial ends must preserve earlier stores.
    unsigned first=off>>3, end=(off+bytes)>>3;
    if (off&4) touched[first++]|=0xf0;
    while (first<end) touched[first++]=0xff;
    if ((off+bytes)&4) touched[end]|=0x0f;
    vram_writes+=bytes>>2;
    zero_stores+=zeros;
    last_store_pc=pc;
    ++vram_batches;
}
int rpc_vram_stm(uint32_t opcode, uint32_t addr, uint32_t pc)
{
    uint32_t pa=rpc_vram_grant(addr);
    if (!pa) return 0;
    unsigned off=pa&(2*MIB-4), bytes=arm_ldm_stm_offset(opcode);
    rpc_stm_words(off,opcode&0x7fff,bytes,pc);
    return 1;
}

#ifndef RPC_BASE79
// Only the native stream stub can call here. Like rpc_pixel_write it
// receives a fresh tracked write grant with matching VA and privilege,
// excluding the current fetch backing. Never look up a second row or
// keep a backing across calls. Reject the entire transfer on a span,
// descriptor alias, tracked RAM or non-VRAM page before any store.
__attribute__((noipa,used))
unsigned rpc_stm_page80(uint32_t list,uint32_t va,uint32_t pc,uint32_t *page)
{
    uintptr_t offset=(uintptr_t)page-(uintptr_t)video;
    uintptr_t index=(offset>>10)|(offset<<(8*sizeof(offset)-10));
    unsigned pos=va&1020;
    unsigned bytes=arm_ldm_stm_offset(list);
    if (!list || list>0x7fff || !arm.stm_writeback_at_end || (arm.event&0x40) ||
        rpc_batch.reference || pos+bytes>1024 || index>=(2*MIB>>10) ||
        table_used[(RPC_RAM_MAX>>10)+index]) return 0;
    rpc_stm_words((unsigned)offset+pos,list,bytes,pc);
    ++rpc_batch.native_stm;
    return 1;
}
#endif


// Unlink every alias before the next fetch. RAM blocks may have one
// matching linear retry left. Non-linear traces can never rearm.
static inline void rpc_drop_watches(unsigned page)
{
    do {
        struct rpc_watch *w=watched[page];
        const uint32_t *base=*w->trusted;
        unsigned retry=w->retry;
        *w->trusted=NULL;
        rpc_unlink(w);
        w->revoked=base;
        w->retry=retry;
    } while (watched[page]);
    ++rpc_batch.unwatch;
}

static inline void track_store(uint32_t a, uint32_t value, unsigned width)
{
    // Both byte and word stores (including STM) reach this point. A stale
    // marker costs one extra flush when the page is reused for other data.
    unsigned page = backing_page(a);
    if (a>=RAM && watched[page]) {
        // A byte or a word (rounded down by mapped_word) touches one
        // 32-byte region. Data alongside code need not disarm the watch.
        // No direct write grants are restored while it remains armed.
        struct rpc_watch *head=watched[page];
        if (!(head->covered & rpc_watch_bit(a)) && !table_used[page]) {
            // Charge one 200-step slice per disjoint store. One store
            // per slice may keep the watch indefinitely. At most seven
            // outstanding stores fit, even when a stream spans slices.
            // A stale deadline across a full wrap can only revoke early.
            uint32_t now=(uint32_t)rpc_batch.completed;
            uint32_t debt=head->burst-now;
            if (debt>7*200) debt=0;
#if defined(RPC_V81) && !defined(RPC_NO_WATCH81)
            // While playing, allow just two outstanding disjoint stores.
            // A ring writer gets its direct path back on the third burst
            // store. Neither a real code write nor a table takes this path.
            if (debt<=(rpc_stream_active ? 200u : 6*200u)) {
#else
            if (!rpc_stream_active && debt<=6*200) {
#endif
                head->burst=now+debt+200;
                ++rpc_batch.watch_kept;
                return;
            }
            ++rpc_batch.watch_busy;
        }
        rpc_drop_watches(page);
    }
    if (table_used[page]) {
#ifdef RPC_WATCH83
        // A VRAM watch protects the entire quarter. Even a disjoint
        // byte store takes down all aliases before the next fetch.
        if (table_used[page]&RPC_VIDEO_WATCH83) {
            if (watched[page]) rpc_drop_watches(page);
            ++rpc_trace80.writes83;
        }
#endif
        if (table_used[page]&1u) invalidate_mappings();
        table_used[page] = 0;
    }
    if (a < RAM) track_vram(a, value, width);
}
#else
// One bit per physical 32-bit RAM slot. Byte writes touch their containing slot.
static uint8_t ram_seen[128 * MIB / 32];
static void track_store(uint32_t a, uint32_t value, unsigned width)
{
    if (a - RAM >= 128 * MIB) {
        track_vram(a, value, width);
        return;
    }
    unsigned slot = (a - RAM) >> 2;
    uint8_t bit = 1u << (slot & 7);
    if (!(ram_seen[slot >> 3] & bit)) {
        ram_seen[slot >> 3] |= bit;
        ++ram_words;
    }
    if (width == 4) {
        ++ram_w32;
        ram_zero32 += value == 0;
    } else ++ram_w8;
    ram_last = width == 4 ? a & ~3u : a;
    ram_pc = current;
}
#endif

static void timer_summary(void);
static void sound_summary(void);
static void desktop_summary(void);
static void apps_summary(void);

static _Noreturn void stop(const char *why, uint32_t detail)
{
    if (empty_reads || empty_writes || vram_writes)
        fprintf(stderr, "Memory SIMM1 empty reads=%llu writes=%llu VRAM writes=%llu\n",
                empty_reads, empty_writes, vram_writes);
#ifndef ICEBIRD_HDMI
    fprintf(stderr, "RAM W32=%llu W8=%u zero32=%llu unique_words=%u last_pa=%08x last_pc=%08x\n",
            ram_w32, ram_w8, ram_zero32, ram_words, ram_last, ram_pc);
#endif
    if (fpa_traps)
        fprintf(stderr, "FPA traps=%u first_resume_seen=%u\n", fpa_traps, !watch_fpa);
    if (swi_entries)
        fprintf(stderr, "SWI entries=%u first_resume_seen=%u\n", swi_entries, !watch_first_swi);
    if (swi_entries)
        fprintf(stderr, "Wimp calls Initialise=%u Poll=%u PollIdle=%u\n",
                wimp_init, wimp_poll, wimp_idle);
    if (gap_reads) fprintf(stderr, "GAP reads=%llu\n", gap_reads);
    vram_summary();
    timer_summary();
    sound_summary();
    desktop_summary();
    apps_summary();
    video_summary();
    if (cursor.accesses)
        fprintf(stderr, "Cursor CURSINIT=%08x CURSCUR=%08x reloads=%u\n",
                cursor.init, cursor.addr, cursor.reloads);
    if (display.writes) preview(getenv("ICEBIRD_BMP"));
    fprintf(stderr, "Last fetch PC=%08x OP=%08x\n", current, last_op);
    fprintf(stderr, "STOP %s detail=%08x pc=%08x steps=%llu\n",
            why, detail, current, steps);
    exit(3);
}

void fatal(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    exit(4);
}
void rpclog(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

static uint32_t *word(uint32_t a, int writing)
{
    if (a < ROM_WINDOW && !writing) return image + a / 4;
    if (a - RAM < rpc_ram_bytes) return main_ram + (a - RAM) / 4;
    // The 2 MiB VRAM is repeated across a 16 MiB aperture.
    if (a - VRAM < 16 * MIB) {
        return video + ((a - VRAM) & (2 * MIB - 1)) / 4;
    }
    stop(writing ? "unmapped write" : "unmapped read", a);
}
// Risc PC IOMD1 bank 0, following RPCEmu mem.c and iomd.c.
// Word and byte accesses both address an 8-bit register every 4 bytes.
static uint8_t romctl[2] = {0x40, 0x40}, vrefcr;
// IOMD1 control latches. No bus wait states or external DMA signals yet.
static uint8_t iotcr, ectcr, dmaext;
static unsigned io_count;

// IOCR bits 1:0 drive SCL and open-drain SDA. Both start released.
// PCF8583 register bytes live only for this process.
enum bus_phase { IDLE, RECEIVE, ACK_SETUP, ACK_CLOCK, SEND, HOST_ACK };
static struct {
    enum bus_phase phase, next;
    uint8_t ctrl, reg, data, ram[256];
    unsigned bits, logs;
    int address, pointer, pull_low;
} bus = { .ctrl = 0x13 };

static uint8_t bcd(unsigned n) { return (n / 10) * 16 + n % 10; }

static void start_send(void)
{
    if (bus.reg < 0x10) {
        time_t now = time(NULL);
        const struct tm *t = gmtime(&now);
        if (t) {
            bus.ram[1] = 0;
            bus.ram[2] = bcd(t->tm_sec);
            bus.ram[3] = bcd(t->tm_min);
            bus.ram[4] = bcd(t->tm_hour);
            bus.ram[5] = (((t->tm_year + 1900) & 3) << 6) | bcd(t->tm_mday);
            bus.ram[6] = (t->tm_wday << 5) | bcd(t->tm_mon + 1);
        }
    }
    bus.data = bus.ram[bus.reg++];
    bus.bits = 0;
    bus.pull_low = !(bus.data & 0x80);
}

static void receive_byte(void)
{
    bus.next = RECEIVE;
    if (bus.address) {
        bus.address = 0;
        if ((bus.data >> 1) != 0x50) bus.next = IDLE;
        else if (bus.data & 1) bus.next = SEND;
        else bus.pointer = 1;
        if (bus.logs++ < 16)
            printf("I2C address=%02x %c %s\n", bus.data >> 1,
                   (bus.data & 1) ? 'R' : 'W', bus.next == IDLE ? "NACK" : "ACK");
    } else if (bus.pointer) {
        bus.reg = bus.data;
        bus.pointer = 0;
    } else {
        bus.ram[bus.reg++] = bus.data;
    }
    bus.phase = ACK_SETUP;
}

static void write_iocr(uint8_t v)
{
    unsigned prev = bus.ctrl;
    bus.ctrl = v;
    if ((prev & v & 2) && ((prev ^ v) & 1) && !bus.pull_low) {
        // SDA transitions while SCL stays high mean START or STOP.
        bus.phase = (v & 1) ? IDLE : RECEIVE;
        bus.address = 1;
        bus.bits = bus.data = 0;
    } else if (!(prev & 2) && (v & 2)) {
        if (bus.phase == RECEIVE) {
            bus.data = (bus.data << 1) | (v & 1);
            if (++bus.bits == 8) receive_byte();
        } else if (bus.phase == SEND) {
            bus.bits++;
        } else if (bus.phase == HOST_ACK) {
            bus.next = (v & 1) ? IDLE : SEND;
        }
    } else if ((prev & 2) && !(v & 2)) {
        switch (bus.phase) {
        case ACK_SETUP:
            bus.pull_low = bus.next != IDLE;
            bus.phase = ACK_CLOCK;
            break;
        case ACK_CLOCK:
        case HOST_ACK:
            bus.pull_low = bus.bits = bus.data = 0;
            bus.phase = bus.next;
            if (bus.phase == SEND) start_send();
            break;
        case SEND:
            if (bus.bits == 8) {
                bus.pull_low = 0;
                bus.phase = HOST_ACK;
            } else {
                bus.pull_low = !(bus.data & (0x80u >> bus.bits));
            }
            break;
        default: break;
        }
    }
}

static unsigned flyback, frame_ticks, frame_edges;
static uint8_t read_iocr(void)
{
    return (flyback << 7) | (bus.ctrl & 0x7e) | 4 | ((!bus.pull_low) && (bus.ctrl & 1));
}

// Power-on state of the Risc PC IOMD. Peripheral event sources come later.
struct irq_bank { uint8_t status, mask; };
static struct irq_bank bank_a = { IOMD_IRQA_FORCE_BIT | IOMD_IRQA_POWER_ON_RESET, 0 };
static struct irq_bank bank_b, bank_c, bank_dma;
// RPCEmu reset levels. Both event inputs are masked at power-on.
static struct irq_bank bank_d = { IOMD_IRQD_EVENT_1 | IOMD_IRQD_EVENT_2, 0 };
static struct irq_bank bank_f = { IOMD_FIQ_FORCE_BIT, 0 };

static uint8_t pending(struct irq_bank b) { return b.status & b.mask; }

static void sync_lines(void)
{
    unsigned irq = pending(bank_a) || pending(bank_b) || pending(bank_d) || pending(bank_dma);
    arm.event = (arm.event & ~3u) | irq | (pending(bank_f) ? 2u : 0u);
}

// IOMD PS/2 startup handshake. Delays are diagnostic ticks, not wire timing.
enum { K_PARITY = 4, K_ENABLE = 8, K_FULL = 0x20, K_EMPTY = 0x80 };
static struct {
    uint8_t status, data, reply;
    unsigned ready_ticks, reply_ticks, logs;
} keyboard;

static uint16_t position[2];
#ifdef ICEBIRD_HDMI
static int rpc_realtime;
#include "rpc_ide.h"
#include "rpc_input.h"
#endif

static void desktop_summary(void)
{
    if (!desktop.enabled) return;
    fprintf(stderr, "Desktop prompt_step=%llu read=%u/%u pending=%u cancelled=%u KBDCR=%02x IRQMSKB=%02x\n",
            desktop.started, desktop.consumed, (unsigned)DESKTOP_BYTES,
            desktop.pending, desktop.cancelled, keyboard.status, bank_b.mask);
    fprintf(stderr, "Desktop OS_CLI=%u OS_Byte19=%u Wimp_ReportError=%u flybacks=%u IRQMSKA=%02x\n",
            desktop.cli, desktop.wait_sync, desktop.errors, frame_edges, bank_a.mask);
}

// Sample once per million steps, independent of BMP capture. Require two
// consecutive matches with the keyboard ready and its RX interrupt enabled.
static void desktop_probe(void)
{
    if (desktop.started) return;
    if (wimp_init || wimp_poll || wimp_idle || !(keyboard.status & K_ENABLE) ||
        !(bank_b.mask & IOMD_IRQB_KEYBOARD_RX) || !supervisor_prompt()) {
        desktop.matches = 0;
        return;
    }
    if (++desktop.matches == 2) {
        desktop.started = steps;
        printf("Desktop prompt matched steps=%llu typing desktop + Return\n", steps);
    }
}

static void keyboard_receive(uint8_t data)
{
    keyboard.data = data;
    keyboard.status |= K_FULL;
    keyboard.status &= ~K_PARITY;
    if (!__builtin_parity((unsigned)data)) keyboard.status |= K_PARITY;
    bank_b.status |= IOMD_IRQB_KEYBOARD_RX;
    sync_lines();
}

// PS/2 set 2: make, F0, key code. The receiver advances on KBDDAT reads only.
static void desktop_tick(void)
{
    unsigned i = desktop.consumed;
    if (i == DESKTOP_BYTES || desktop.cancelled || desktop.pending || steps < desktop.next ||
        keyboard.reply_ticks || !(bank_b.mask & IOMD_IRQB_KEYBOARD_RX) ||
        (keyboard.status & (K_ENABLE | K_EMPTY | K_FULL)) != (K_ENABLE | K_EMPTY)) return;
    if (i == RETURN_MAKE) checkpoint("typed");
    uint8_t data = i % 3 == 1 ? 0xf0 : desktop_keys[i/3];
    desktop.pending = 1;
    keyboard_receive(data);
    if (i % 3 == 0)
        printf("Desktop make=%02x key=%u steps=%llu\n", data, i/3+1, steps);
}

static void desktop_read(void)
{
    desktop.pending = 0;
    unsigned i = ++desktop.consumed;
    // At 200M diagnostic steps/s, hold for 20 ms, space break bytes by
    // 1 ms and wait 15 ms before pressing the next key.
    desktop.next = steps + (i % 3 == 1 ? 4000000 : i % 3 == 2 ? 200000 : 3000000);
    if (i == RETURN_MAKE + 1)
        printf("Desktop Return read pc=%08x steps=%llu\n", current, steps);
    if (i == DESKTOP_BYTES)
        printf("Desktop sequence read steps=%llu\n", steps);
}

static void keyboard_tick(void)
{
    if (keyboard.ready_ticks && !--keyboard.ready_ticks) {
        keyboard.status |= K_EMPTY;
        bank_b.status |= IOMD_IRQB_KEYBOARD_TX;
        sync_lines();
    }
    if (keyboard.reply_ticks && !(keyboard.status & K_FULL) && !--keyboard.reply_ticks) {
        keyboard_receive(keyboard.reply);
    } else if (desktop.started && desktop.consumed < DESKTOP_BYTES && !desktop.cancelled) {
        desktop_tick();
    }
#ifdef ICEBIRD_HDMI
    uint8_t byte;
    if (rpc_realtime && !desktop.pending && !keyboard.reply_ticks &&
        (keyboard.status & (K_ENABLE | K_EMPTY | K_FULL)) == (K_ENABLE | K_EMPTY) &&
        (bank_b.mask & IOMD_IRQB_KEYBOARD_RX) && rpc_key_pop(&byte))
        keyboard_receive(byte);
#endif
}

static uint8_t keyboard_io(unsigned reg, int write, uint8_t value)
{
    if (reg == 8) {
        if (!write) value = keyboard.status;
        else if (!(value & K_ENABLE)) {
            if (desktop.started && desktop.consumed < DESKTOP_BYTES) {
                desktop.pending = 0;
                desktop.cancelled = 1;
            }
            keyboard.status = 0;
            keyboard.ready_ticks = keyboard.reply_ticks = 0;
            bank_b.status &= ~(IOMD_IRQB_KEYBOARD_RX | IOMD_IRQB_KEYBOARD_TX);
            sync_lines();
        } else if (!(keyboard.status & K_ENABLE)) {
            keyboard.status = K_ENABLE;
            keyboard.ready_ticks = 1;
        }
    } else if (!write) {
        value = keyboard.data;
        if (desktop.pending) desktop_read();
        keyboard.status &= ~K_FULL;
        bank_b.status &= ~IOMD_IRQB_KEYBOARD_RX;
        sync_lines();
    } else if (keyboard.status & K_ENABLE) {
        if (keyboard.reply_ticks) stop("keyboard command pending", value);
        if (value == 0xff && desktop.started && desktop.consumed < DESKTOP_BYTES)
            desktop.cancelled = 1;
        keyboard.status &= ~K_EMPTY;
        bank_b.status &= ~IOMD_IRQB_KEYBOARD_TX;
        sync_lines();
        keyboard.ready_ticks = 1;
        // Match RPCEmu's reset self-test reply and generic command ACK.
        keyboard.reply = value == 0xff ? 0xaa : 0xfa;
        keyboard.reply_ticks = value == 0xff ? 20 : 4;
#ifdef ICEBIRD_HDMI
        rpc_key_command(value);
#endif
    }
#ifdef ICEBIRD_HDMI
    if (rpc_realtime) return value; // Never trace user keystrokes.
#endif
    if (keyboard.logs++ < 24)
        printf("IOMD %c %s value=%02x pc=%08x IRQB=%02x lines=%u\n",
               write ? 'W' : 'R', reg == 8 ? "KBDCR" : "KBDDAT",
               (unsigned)value, current, (unsigned)bank_b.status, (unsigned)(arm.event & 3));
    return value;
}

// Diagnostic timebase: 100 interpreter steps per 500 ns timer tick.
// Deterministic for traces, not a cycle model of SA-110 execution.
struct countdown {
    uint16_t reload, count, snapshot;
    unsigned expiries;
};
static struct countdown clocks[2] = {
    {0xffff, 0xffff, 0, 0}, {0xffff, 0xffff, 0, 0}
};
static unsigned timer_accesses;
#ifdef ICEBIRD_HDMI
static struct {
    unsigned enabled;
    uint32_t pc, store;
    unsigned long long latch_step, laps, start_tick, first_poll_tick;
} boot_timer;
#endif

#include "rpc_fdc87.h"

// IOMD sound DMA channel 0. Live PCM uses rpc_audio.h. The diagnostic
// sink uses a 2 MHz timebase and polls sound every 2 ms like RPCEmu.
static struct {
    uint32_t addr[4];
    uint8_t status, control, initialized;
    unsigned programming, generation;
    unsigned hz, phase, logs, swaps, frames, skipped;
    int count;
} sd0 = {
    .status = IOMD_DMA_STATUS_INTERRUPT | IOMD_DMA_STATUS_OVERRUN,
    .hz = 41666, .count = 100000
};

static void sound_summary(void)
{
    if (!sd0.logs) return;
    fprintf(stderr, "SD0 control=%02x status=%02x rate=%u swaps=%u frames=%u skipped=%u\n",
            (unsigned)sd0.control, (unsigned)sd0.status, sd0.hz,
            sd0.swaps, sd0.frames, sd0.skipped);
}

static uint32_t sound_io(unsigned reg, int write, uint32_t data)
{
    static const char *const labels[] = {
        "SD0CURA", "SD0ENDA", "SD0CURB", "SD0ENDB", "SD0CR", "SD0ST"
    };
    unsigned slot = (reg - 0x180) / 4;
    if (!write) {
        // Address readback is zero on the standard (non-Kinetic) Risc PC.
        data = slot == 5 ? sd0.status : 0;
    } else if (slot < 4) {
        sd0.addr[slot] = data;
        // Keep the existing register/IRQ behaviour. A live DMA reader
        // between CUR and END must not pair a new page with an old size.
        unsigned bit = 1u << (slot >> 1);
        if (slot & 1) sd0.programming &= ~bit;
        else sd0.programming |= bit;
        sd0.status &= IOMD_DMA_STATUS_BUFFER;
        bank_dma.status &= ~IOMD_IRQDMA_SOUND_0;
        sync_lines();
    } else if (slot == 4) {
        sd0.control = data & 0xff;
        if ((data & 0x80) || !(data & 0x20)) {
            ++sd0.generation;
            sd0.programming = 0;
        }
        if (data & 0x80) {
            sd0.initialized = 1;
            sd0.status = IOMD_DMA_STATUS_INTERRUPT | IOMD_DMA_STATUS_OVERRUN;
            bank_dma.status |= IOMD_IRQDMA_SOUND_0;
            sync_lines();
        }
    }
    if (sd0.logs++ < 36)
        printf("IOMD %c %s value=%08x pc=%08x status=%02x DMA=%02x lines=%u\n",
               write ? 'W' : 'R', labels[slot], data, current, (unsigned)sd0.status,
               (unsigned)bank_dma.status, (unsigned)(arm.event & 3));
    return data;
}

#ifdef ICEBIRD_HDMI
static int rpc_pcm_live;
#endif

static void sound_tick(void)
{
#ifdef ICEBIRD_HDMI
    if (rpc_pcm_live) return;
#endif
    if (++sd0.phase < 4000) return;
    sd0.phase = 0;
    if (!sd0.initialized || !(sd0.control & 0x20)) return;
    sd0.count -= 4000;
    if (sd0.count >= 0) return;
    unsigned slot = (sd0.status & IOMD_DMA_STATUS_BUFFER) * 2;
    uint32_t page = sd0.addr[slot] & 0xfffff000u;
    unsigned start = sd0.addr[slot] & 0xff0;
    unsigned end = (sd0.addr[slot+1] & 0xff0) + 16;
    unsigned frames = end > start ? (end - start) / 4 : 0;
    // At most one completion per poll. Bound the backlog on short buffers.
    int period = frames ? (int)(frames * 2000000u / sd0.hz) : 4000;
    sd0.count += period;
    if (sd0.count < -4000) sd0.count = -4000;
    if (frames && page - RAM < rpc_ram_bytes) sd0.frames += frames;
    else ++sd0.skipped;
    sd0.status |= IOMD_DMA_STATUS_INTERRUPT | IOMD_DMA_STATUS_OVERRUN;
    sd0.status ^= IOMD_DMA_STATUS_BUFFER;
    bank_dma.status |= IOMD_IRQDMA_SOUND_0;
    sync_lines();
    if (++sd0.swaps <= 8)
        printf("SD0 done=%c page=%08x start=%03x end=%04x frames=%u rate=%u status=%02x lines=%u\n",
               slot ? 'B' : 'A', page, start, end, frames, sd0.hz,
               (unsigned)sd0.status, (unsigned)(arm.event & 3));
}

// One gesture at a time. Only the guest moves the visible cursor and
// dispatches events. The counters persist across targets.
enum pointer_phase { OFF, WAITING, MOVING, DOWN, UP, DONE, BLOCKED };
enum target { APPS_ICON, PAINT_FILE, PAINT_BAR, PAINT_OK, BLACK, STROKE, PARK };
static const char *const targets[] = {
    "Apps", "Paint file", "Paint bar", "Paint OK", "Draw black", "Draw pen", "Draw park"
};
static const char *const shots[] = {"target", "paint-target", "paint-bar", "paint-ok"};
static struct gesture {
    enum pointer_phase phase;
    unsigned match, started, moves, last_move, axes, settled;
    unsigned pressed, released, down_reads, up_reads, clicks, creates, opens;
    unsigned long long stores;
    int x, y, tx, ty;
} mouse, apps_result, paint_result;
static struct {
    enum target target;
    unsigned enabled, init, icon, dialog, visible, created, selected, opens, errors;
    unsigned width, height, area, name, created_frame, sprite_mode;
    int ox, oy, x, y;
    // At most one synchronous Wimp or SpriteOp return is of interest.
    unsigned resume, mode, call, block;
} paint;

// Each polyline is one continuous Select drag. The upper strip of the
// v0.0.38 editor is clear of both floating palettes. Coordinates refer to
// the visible arrow, with y increasing downwards. Zero terminates a stroke.
struct point { int x, y; };
static const struct point strokes[][8] = {
    {{142,86},{166,62}},                                      // /
    {{185,66},{185,82}},                                      // I
    {{217,66},{201,66},{197,70},{197,78},{201,82},{217,82}},   // C
    {{249,66},{229,66},{229,82},{249,82}},                    // E
    {{230,74},{244,74}},
    {{261,82},{261,66},{278,66},{281,69},{281,71},{278,74},{262,74}}, // B
    {{279,75},{281,77},{281,79},{278,82},{262,82}},
    {{293,66},{293,82}},                                      // I
    {{305,82},{305,66},{322,66},{325,69},{325,71},{322,74},{306,74}}, // R
    {{318,75},{325,82}},
    {{337,82},{337,66},{352,66},{357,71},{357,77},{352,82},{338,82}}  // D
};
enum { STROKES = sizeof strokes / sizeof strokes[0],
       STRIP_X = 112, STRIP_Y = 58, STRIP_BYTES = 37, STRIP_ROWS = 35 };
static struct {
    unsigned enabled, line_only, stroke, vertex, pixels, diagonal, finished, waits;
    int dx, dy; // hardware pointer to painted pixel, calibrated on first dot
    uint8_t expected[STRIP_ROWS][STRIP_BYTES];
    unsigned sprite_calls, sprite_changes, byte_addr, bit;
    int sx, sy;
} draw;

static unsigned black_pixels(const uint8_t *src, unsigned row, unsigned first, unsigned bytes)
{
    unsigned total = 0;
    for (unsigned i = 0; i < bytes; ++i)
        total += __builtin_popcount(src[row*80 + first+i]);
    return total;
}

// Count pixels in the raw icon and label separately. The hardware pointer
// cannot cover them in VRAM. A different mode or layout must never click.
static int mono_desktop(void)
{
    return boot_layout() && (display.palette[0] & 0xffffff) == 0xffffff &&
           !(display.palette[1] & 0xffffff) && (video_ctrl & 0x20);
}

static int apps_icon(void)
{
    const uint8_t *src = (const uint8_t *)video;
    if (black_pixels(src,222,1,5) != 40 || black_pixels(src,255,1,5) != 40 ||
        black_pixels(src,245,1,5) != 0 || black_pixels(src,244,1,5) != 34) return 0;
    unsigned icon = 0, label = 0;
    for (unsigned y = 230; y <= 244; ++y) icon += black_pixels(src,y,1,5);
    for (unsigned y = 246; y <= 253; ++y) label += black_pixels(src,y,1,5);
    return icon == 222 && label == 114;
}

static int ink(int x, int y)
{
    const uint8_t *src = (const uint8_t *)video;
    return (src[y*80+x/8] >> (x%8)) & 1;
}

// v0.0.37 Apps directory, second icon in the second row. The region
// immediately left of Display must still be empty before launching Paint.
static int paint_file(void)
{
    const uint8_t *src = (const uint8_t *)video;
    if (!apps_icon() || black_pixels(src,10,15,6) != 48 ||
        black_pixels(src,75,15,6) != 48) return 0;
    unsigned icon = 0, label = 0;
    for (unsigned y = 45; y <= 62; ++y) icon += black_pixels(src,y,15,6);
    for (unsigned y = 64; y <= 73; ++y) label += black_pixels(src,y,15,6);
    for (unsigned y = 224; y <= 253; ++y)
        if (black_pixels(src,y,56,13)) return 0;
    return icon == 171 && label == 147;
}

static int pointer_target(int *tx, int *ty)
{
    if (!mono_desktop()) return 0;
    switch (paint.target) {
    case APPS_ICON:
        *tx = 26;
        *ty = 238;
        return (wimp_poll || wimp_idle) && apps_icon();
    case PAINT_FILE:
        *tx = 142;
        *ty = 54;
        return paint_file();
    case PAINT_BAR: {
        // Require the new right-hand icon and the two matching guest calls.
        if (!paint.init || !paint.icon || !apps_icon()) return 0;
        int left = 552, right = 0, top = 254, bottom = 0, pixels = 0;
        for (int y = 224; y <= 253; ++y)
            for (int x = 448; x < 552; ++x) {
                if (!ink(x,y)) continue;
                if (x < left) left = x;
                if (x > right) right = x;
                if (y < top) top = y;
                if (y > bottom) bottom = y;
                ++pixels;
            }
        *tx = (left+right+1)/2;
        *ty = (top+bottom+1)/2;
        return pixels >= 48 && right-left >= 12 && right-left <= 52 && bottom-top >= 7;
    }
    case PAINT_OK: {
        if (!paint.visible) return 0;
        *tx = paint.x;
        *ty = paint.y;
        // Require the button to have been painted, not just requested.
        unsigned pixels = 0;
        for (int y = *ty-4; y <= *ty+4; ++y)
            for (int x = *tx-10; x <= *tx+10; ++x) pixels += ink(x,y);
        return pixels >= 8 && pixels < 180;
    }
    default: return 0; // Drawing uses precise movement and held-button feedback.
    }
}

// The arrow in this mode has transparent padding before the tip.
static int arrow_tip(int *x, int *y)
{
    struct cursor_view v = cursor_view();
    if (!v.shape || v.height != 11) return 0;
    for (int col = 0; col < 32; ++col) {
        if ((v.shape[col/4] >> (2*(col%4))) & 3) {
            *x = v.x + col;
            *y = v.y;
            return *x >= 0 && *x < 640 && *y >= 0 && *y < 256;
        }
    }
    return 0;
}

static int mouse_delta(int error)
{
    if (error < -24) return -24;
    if (error > 24) return 24;
    return error;
}

static void press_select(void)
{
    mouse.pressed = frame_edges;
    mouse.stores = vram_writes;
    mouse.phase = DOWN;
    mouse.down_reads = mouse.up_reads = 0;
    ++mouse.clicks;
    printf("%s Select down steps=%llu tip=%d,%d click=%u\n",
           targets[paint.target], steps, mouse.x, mouse.y, mouse.clicks);
}

static void release_select(void)
{
    mouse.phase = UP;
    mouse.released = frame_edges;
    printf("%s Select up steps=%llu down_reads=%u\n",
           targets[paint.target], steps, mouse.down_reads);
}

static void move_counters(int dx, int dy)
{
    position[0] = (uint16_t)(position[0] + dx);
    position[1] = (uint16_t)(position[1] - dy);
    mouse.axes = 0;
    mouse.last_move = frame_edges;
    ++mouse.moves;
}

static void next_target(void)
{
    if (paint.target == APPS_ICON) {
        apps_result = mouse;
        apps_result.phase = DONE;
        apps_result.stores = vram_writes - mouse.stores;
    } else if (paint.target == PAINT_OK) {
        paint_result = mouse;
        paint_result.phase = DONE;
    }
    ++paint.target;
    mouse = (struct gesture){.phase = WAITING};
}

static void after_release(void)
{
    unsigned gap = frame_edges - mouse.released;
    if (paint.target == APPS_ICON) {
        if (gap < 25) return;
        checkpoint("after");
        if (!paint.enabled) {
            mouse.phase = DONE;
            return;
        }
    }
    if (!mouse.down_reads || !mouse.up_reads) {
        if (gap >= 10) mouse.phase = BLOCKED;
        return;
    }
    if (paint.target == PAINT_FILE && mouse.clicks == 1) {
        // Wimp can change the pointer and invert the icon after click one.
        // Lock both counters through the pair. Never send a late second click.
        if (gap < 4) return;
        if (gap > 10 || !mono_desktop()) mouse.phase = BLOCKED;
        else press_select();
        return;
    }
    if (paint.target == PAINT_OK) {
        if (gap >= 25 && paint.created && paint.selected && paint.opens &&
            frame_edges - paint.created_frame >= 15) {
            checkpoint("paint-result");
            if (draw.enabled) next_target();
            else mouse.phase = DONE;
        }
        return;
    }
    if (gap >= 5) next_target();
}

// Compare the entire strip in guest VRAM, excluding the independent VIDC
// cursor. A transient redraw or a few dark pixels cannot pass this test.
static int strip_matches(void)
{
    const uint8_t *src = (const uint8_t *)video + 80*STRIP_Y + STRIP_X/8;
    for (unsigned row = 0; row < STRIP_ROWS; ++row)
        if (memcmp(src + row*80,draw.expected[row],STRIP_BYTES)) return 0;
    return 1;
}

static int ink_rect(int x, int y, int width, int height)
{
    int total = 0;
    for (int j = 0; j < height; ++j)
        for (int i = 0; i < width; ++i) total += ink(x+i,y+j);
    return total;
}

static int paint_layout(void)
{
    // Editor top edge, tools window, Set/clear pixels label, colour cells.
    return paint.selected && !paint.visible && paint.width == 640 && paint.height == 256 &&
           paint.sprite_mode == 0 && ink_rect(104,54,316,1) == 316 &&
           ink_rect(192,95,214,1) == 214 && ink_rect(200,158,196,12) == 272 &&
           ink_rect(426,55,30,15) == 450 && ink_rect(460,56,20,13) == 19 &&
           strip_matches();
}

static void draw_block(const char *reason)
{
    if (mouse.phase == DOWN) release_select();
    mouse.phase = BLOCKED; // board_input immediately reports all buttons up
    printf("Draw blocked %s steps=%llu target=%s tip=%d,%d want=%d,%d axes=%u pixels=%u\n",
           reason,steps,targets[paint.target],mouse.x,mouse.y,mouse.tx,mouse.ty,
           mouse.axes,draw.pixels);
    printf("Draw editor top=%d tools=%d label=%d black=%d white=%d strip_match=%d\n",
           ink_rect(104,54,316,1),ink_rect(192,95,214,1),ink_rect(200,158,196,12),
           ink_rect(426,55,30,15),ink_rect(460,56,20,13),strip_matches());
    checkpoint("paint-error");
}

static void draw_move(enum target target, int x, int y)
{
    paint.target = target;
    mouse = (struct gesture){.phase = MOVING, .tx = x, .ty = y};
    draw.waits = 0;
}

static void begin_stroke(void)
{
    struct point p = strokes[draw.stroke][0];
    draw.vertex = 1;
    draw_move(STROKE,p.x,p.y);
}

// Only the guest can paint a pixel. Calibrate the pointer hotspot on the
// first one, then require a new black dot at every subsequent target.
static void drag_point(void)
{
    if (!draw.pixels) {
        int found = 0;
        for (int y = -3; y <= 3; ++y)
            for (int x = -4; x <= 4; ++x)
                if (ink(mouse.tx+x,mouse.ty+y)) {
                    draw.dx = x;
                    draw.dy = y;
                    ++found;
                }
        if (found != 1) return;
        printf("Draw first black pixel=%d,%d offset=%d,%d steps=%llu\n",
               mouse.tx+draw.dx,mouse.ty+draw.dy,draw.dx,draw.dy,steps);
    }
    int x = mouse.tx + draw.dx, y = mouse.ty + draw.dy;
    unsigned col = x - STRIP_X, row = y - STRIP_Y;
    if (col >= STRIP_BYTES*8 || row >= STRIP_ROWS) {
        draw_block("outside canvas strip");
        return;
    }
    if (!ink(x,y)) return;
    draw.expected[row][col/8] |= 1u << (col%8);
    ++draw.pixels;
    draw.waits = 0;
    const struct point *path = strokes[draw.stroke];
    if (path[draw.vertex].x == mouse.tx && path[draw.vertex].y == mouse.ty)
        ++draw.vertex;
    struct point next = path[draw.vertex];
    if (!next.x) {
        release_select();
        return;
    }
    // All segments are axial or 45 degrees. Move only one pixel per
    // acknowledged point, as Paint samples the mouse on Wimp null events.
    mouse.tx += (next.x > mouse.tx) - (next.x < mouse.tx);
    mouse.ty += (next.y > mouse.ty) - (next.y < mouse.ty);
    move_counters(mouse.tx-mouse.x,2*(mouse.ty-mouse.y));
}

static void draw_frame(void)
{
    if (!mono_desktop() || desktop.errors || paint.errors) {
        draw_block("mode or guest error");
        return;
    }
    if (++draw.waits > 16) {
        draw_block(mouse.phase == WAITING ? "editor layout" :
                   mouse.phase == DOWN ? "pen feedback timeout" :
                   mouse.phase == UP ? "release or redraw timeout" : "motion timeout");
        return;
    }
    if (mouse.phase == WAITING) {
        if (!paint_layout()) { mouse.match = 0; return; }
        if (++mouse.match == 3) draw_move(BLACK,440,62);
        return;
    }
    if (mouse.phase == DOWN && paint.target == BLACK) {
        if (mouse.down_reads && frame_edges - mouse.pressed >= 4) {
            release_select();
            draw.waits = 0;
        }
        return;
    }
    if (mouse.phase == UP) {
        if (!mouse.up_reads || frame_edges - mouse.released < 4 || !strip_matches()) return;
        if (paint.target == BLACK) {
            // Paint prints the selected colour number over the solid cell.
            int n = ink_rect(432,56,16,13);
            if (n < 120 || n == 208) return;
            printf("Draw black selected steps=%llu\n", steps);
            checkpoint("paint-black");
            begin_stroke();
        } else {
            ++draw.stroke;
            printf("Draw stroke=%u pixels=%u sprite_changes=%u steps=%llu\n",
                   draw.stroke,draw.pixels,draw.sprite_changes,steps);
            if (draw.stroke == 1 || draw.stroke == STROKES)
                draw_move(PARK,draw.stroke == 1 ? 176 : 410,106);
            else begin_stroke();
        }
        return;
    }

    int x, y;
    if ((mouse.moves && mouse.axes != 3) || !arrow_tip(&x,&y)) return;
    int same = mouse.moves && mouse.x == x && mouse.y == y;
    mouse.x = x;
    mouse.y = y;
    if (mouse.phase == DOWN) {
        if (mouse.down_reads && x == mouse.tx && y == mouse.ty) drag_point();
        return;
    }
    if (x != mouse.tx || y != mouse.ty) {
        if (same) return; // never queue a second delta behind an unseen move
        if (mouse.moves >= 40) { draw_block("motion limit"); return; }
        mouse.settled = draw.waits = 0;
        move_counters(mouse_delta(mouse.tx-x),mouse_delta(2*(mouse.ty-y)));
        return;
    }
    if (!strip_matches() || ++mouse.settled < 3) return;
    if (paint.target == PARK) {
        if (!draw.diagonal) {
            draw.diagonal = draw.pixels;
            printf("Draw diagonal verified pixels=%u steps=%llu\n", draw.pixels,steps);
            checkpoint("paint-diagonal");
            if (!draw.line_only) { begin_stroke(); return; }
        } else {
            printf("Draw ICEBIRD verified pixels=%u steps=%llu\n", draw.pixels,steps);
            checkpoint("paint-icebird");
        }
        draw.finished = 1;
        mouse.phase = DONE;
        return;
    }
    if (paint.target == BLACK && !paint_layout()) {
        draw_block("palette changed");
        return;
    }
    draw.waits = 0;
    press_select();
}

// Once per 50 Hz diagnostic flyback. Release is unconditional even if a
// new window hides the icon or changes the screen mode while Select is down.
static void pointer_frame(void)
{
    if (mouse.phase == OFF || mouse.phase == DONE || mouse.phase == BLOCKED) return;
    if (paint.target >= BLACK) { draw_frame(); return; }
    if (mouse.phase == DOWN) {
        unsigned held = frame_edges - mouse.pressed;
        if (held >= 4 && (mouse.down_reads || held >= 10)) release_select();
        return;
    }
    if (paint.enabled && (desktop.errors || paint.errors)) {
        mouse.phase = BLOCKED;
        checkpoint("paint-error");
        return;
    }
    if (mouse.phase == UP) {
        after_release();
        return;
    }

    int x, y, tx, ty;
    if (!pointer_target(&tx, &ty) || !arrow_tip(&x, &y)) {
        mouse.match = mouse.settled = 0;
        return;
    }
    if (mouse.tx != tx || mouse.ty != ty) {
        mouse.tx = tx;
        mouse.ty = ty;
        mouse.match = mouse.settled = 0;
    }
    if (++mouse.match < 3) return;
    if (mouse.phase == WAITING) {
        mouse.phase = MOVING;
        mouse.started = frame_edges;
        printf("%s icon matched steps=%llu tip=%d,%d target=%d,%d\n",
               targets[paint.target], steps, x, y, tx, ty);
        if (paint.target == APPS_ICON) checkpoint("before");
        if (paint.target == PAINT_OK) checkpoint("paint-dialog");
    }

    // Avoid accumulating deltas while the guest is busy. Allow several
    // frames for a sampled movement to reach the VIDC cursor registers.
    if (mouse.moves && mouse.axes != 3) return;
    int same = x == mouse.x && y == mouse.y;
    if (mouse.moves && same && frame_edges - mouse.last_move < 4) return;
    mouse.x = x;
    mouse.y = y;
    int ex = tx - x, ey = ty - y;
    if (abs(ex) <= 4 && abs(ey) <= 3) {
        mouse.settled = same ? mouse.settled+1 : 1;
        if (mouse.settled < 4 || (!mouse.moves && paint.target == APPS_ICON)) return;
        const uint8_t *src = (const uint8_t *)video;
        if (paint.target == APPS_ICON && frame_edges - mouse.started < 250 &&
            black_pixels(src,61,18,44) == 352 && !black_pixels(src,64,18,44))
            return;
        checkpoint(shots[paint.target]);
        press_select();
        return;
    }

    mouse.settled = 0;
    if (mouse.moves >= 80) return;
    // Screen y grows down, IOMD y grows up. Correct against the visible
    // pointer after each movement instead of assuming a fixed pixel gain.
    int dx = abs(ex) <= 4 ? 0 : mouse_delta(ex/2);
    int dy = abs(ey) <= 3 ? 0 : mouse_delta(ey);
    move_counters(dx,dy);
    if (mouse.moves <= 4 || mouse.moves % 8 == 0)
        printf("%s move=%u tip=%d,%d delta=%d,%d counters=%04x,%04x\n",
               targets[paint.target], mouse.moves, x, y, dx, -dy, position[0], position[1]);
}

static void apps_summary(void)
{
    static const char *const phases[] = {"off","waiting","moving","down","up","done","blocked"};
    if (mouse.phase == OFF) return;
    const struct gesture *a = paint.target == APPS_ICON ? &mouse : &apps_result;
    fprintf(stderr, "Apps phase=%s moves=%u tip=%d,%d axes=%u down_reads=%u up_reads=%u MouseStep=%u\n",
            phases[a->phase], a->moves, a->x, a->y,
            a->axes, a->down_reads, a->up_reads, bus.ram[0x12]);
    if (a->pressed)
        fprintf(stderr, "Apps after press Wimp_CreateWindow=%u Wimp_OpenWindow=%u VRAM stores=%llu\n",
                a->creates, a->opens, a == &mouse ? vram_writes - a->stores : a->stores);
    if (!paint.enabled) return;
    const struct gesture *p = paint.target < BLACK ? &mouse : &paint_result;
    fprintf(stderr, "Paint phase=%s target=%s moves=%u tip=%d,%d clicks=%u down_reads=%u up_reads=%u\n",
            phases[p->phase], targets[paint.target < BLACK ? paint.target : PAINT_OK],
            p->moves, p->x, p->y, p->clicks, p->down_reads, p->up_reads);
    fprintf(stderr, "Paint init=%u icon=%u dialog=%08x visible=%u created=%u selected=%u opens=%u errors=%u\n",
            paint.init, paint.icon, paint.dialog, paint.visible, paint.created, paint.selected,
            paint.opens, paint.errors);
    if (draw.enabled)
        fprintf(stderr, "Draw phase=%s strokes=%u diagonal=%u pixels=%u sprite_calls=%u sprite_changes=%u final_match=%u\n",
                paint.target < BLACK ? "waiting" : phases[mouse.phase],draw.stroke,
                draw.diagonal,draw.pixels,draw.sprite_calls,draw.sprite_changes,
                draw.finished && mono_desktop() && strip_matches());
}

#ifdef ICEBIRD_HDMI
#include "rpc_clock.h"
#endif

static void tick_timers(void)
{
    keyboard_tick();
#ifdef ICEBIRD_HDMI
    rpc_ide_tick();
    if (rpc_realtime) {
        // The FDC handshake and diagnostic sound sink remain CPU-paced.
        fdc_tick();
        sound_tick();
        return;
    }
#endif
    // Once Return reaches the guest, supply a diagnostic 50 Hz display
    // clock, even on an unchanged screen. IOCR is high for 1 ms. The
    // interrupt remains latched until the guest acknowledges IRQRQA.
    if (desktop.consumed > RETURN_MAKE
#ifdef ICEBIRD_HDMI
        || wimp_init || (bank_a.mask & IOMD_IRQA_FLYBACK)
#endif
    ) {
        if (++frame_ticks == 40000) {
            frame_ticks = 0;
            ++frame_edges;
            flyback = 1;
            if (video_ctrl & 0x20) {
                cursor.addr = cursor.init;
                ++cursor.reloads;
            }
            pointer_frame();
            bank_a.status |= IOMD_IRQA_FLYBACK;
            sync_lines();
        } else if (frame_ticks == 2000) {
            flyback = 0;
        }
    }
    fdc_tick();
    sound_tick();
    for (unsigned i = 0; i < 2; ++i) {
        struct countdown *t = &clocks[i];
        if (t->count || !t->reload) {
            --t->count;
        } else {
            t->count = t->reload - 1;
            ++t->expiries;
            bank_a.status |= i ? IOMD_IRQA_TIMER_1 : IOMD_IRQA_TIMER_0;
            sync_lines();
        }
    }
}

static void timer_summary(void)
{
    if (!timer_accesses) return;
    for (unsigned i = 0; i < 2; ++i)
        fprintf(stderr, "T%u reload=%04x count=%04x latch=%04x expiries=%u\n",
                i, (unsigned)clocks[i].reload, (unsigned)clocks[i].count,
                (unsigned)clocks[i].snapshot, clocks[i].expiries);
}

static uint32_t timer_io(uint32_t a, int write, uint8_t value)
{
    static const char *const labels[] = {"LOW", "HIGH", "GO", "LAT"};
    unsigned i = (a >> 4) & 1, part = (a >> 2) & 3;
    struct countdown *t = &clocks[i];
    if (write) {
#ifdef ICEBIRD_HDMI
        if (rpc_realtime) {
            rpc_sync(rpc_now());
            if (part == 2) {
                t->count = t->reload;
                return value;
            }
        }
#endif
        switch (part) {
        case 0: t->reload = (t->reload & 0xff00u) | value; break;
        case 1: t->reload = (t->reload & 0xffu) | ((unsigned)value << 8); break;
        case 2: t->count = t->reload - 1; break;
        case 3: t->snapshot = t->count; break;
        }
    } else {
        if (part > 1) stop("unsupported timer read", a);
        value = (uint8_t)(t->snapshot >> (8 * part));
    }
#ifdef ICEBIRD_HDMI
    // Both accesses pass through the normal MMU, permissions, device
    // decoder and timer logic. The CPU may recognise a repeated poll
    // only immediately after this pair, before the next timer boundary.
    if (boot_timer.enabled && !i) {
        if (write && part==3) {
            boot_timer.pc=current;
            boot_timer.store=last_op;
            boot_timer.latch_step=steps;
        } else if (!write && !part && boot_timer.latch_step+1==steps &&
                   current==boot_timer.pc+4 && timer_accesses>=24) {
            rpc_batch.boot_poll=1;
        }
    }
#endif
    if (timer_accesses++ < 24)
        printf("IOMD %c T%u%s addr=%08x value=%02x pc=%08x\n",
               write ? 'W' : 'R', i, labels[part], a, (unsigned)value, current);
    return value;
}

static int iomd_bank(uint32_t a)
{
    return (a & 0xffc70000u) == 0x03000000u;
}

#ifdef ICEBIRD_HDMI
__attribute__((used,section("rpc_mmio_pc")))
#endif
static uint32_t io_access(uint32_t a, int write, uint32_t data)
{
    unsigned reg = a & 0x1fc;
#ifdef ICEBIRD_HDMI
    rpc_clock_barrier(write && reg>=0x040 && reg<=0x05c);
#endif
    uint8_t value = (uint8_t)data;
    const char *name = NULL;
    // Risc PC quadrature counters. Guest writes set the low 16 bits.
    if (reg == 0x0a0 || reg == 0x0a4) {
        static unsigned logs;
        unsigned axis = (reg - 0x0a0) / 4;
        if (write) position[axis] = (uint16_t)data;
        else if (mouse.phase == MOVING || (paint.target == STROKE && mouse.phase == DOWN))
            mouse.axes |= 1u << axis;
        if (logs++ < 16)
            printf("IOMD %c MOUSE%c addr=%08x value=%04x pc=%08x\n",
                   write ? 'W' : 'R', axis ? 'Y' : 'X', a,
                   (unsigned)position[axis], current);
        return position[axis];
    }
    if (reg == 4 || reg == 8) return keyboard_io(reg, write, value);
    if (reg >= 0x040 && reg <= 0x05c) return timer_io(a, write, value);
    if (reg >= 0x180 && reg <= 0x194) return sound_io(reg, write, data);
    // IOMD specification, fig. 4.9b. Separate 29-bit read/write latches.
    if (reg == 0x1c0 || reg == 0x1c4) {
        uint32_t *latch = reg == 0x1c4 ? &cursor.init : &cursor.addr;
        if (write) *latch = data & 0x1fffffffu;
        if (cursor.accesses++ < 12)
            printf("IOMD %c %s addr=%08x latched=%08x pc=%08x\n", write ? 'W' : 'R',
                   reg == 0x1c4 ? "CURSINIT" : "CURSCUR", a, *latch, current);
        return *latch;
    }
    if (reg >= 0x1d0 && reg <= 0x1dc) {
        static const char *const labels[] = {"VIDCUR","VIDEND","VIDSTART","VIDINIT"};
        unsigned slot = (reg - 0x1d0) / 4;
        if (write) {
            // A two-bank VRAM display may scroll in 8-byte units. DRAM
            // requires quad-word alignment. Preserve the VIDINIT last bit.
            uint32_t mask = slot == 3 ? 0xfffffff0u : 0x1ffffff0u;
            if (slot == 3 && (data & 0x1f000000u) == VRAM) mask |= 8;
#ifdef ICEBIRD_HDMI
            if (slot == 3 && ((video_addr[3] ^ (data & mask)) & 0x1fffffffu))
                ++vidinit_changes84;
#endif
            video_addr[slot] = data & mask;
        }
        if (io_count++ < 32)
            printf("IOMD %c %s addr=%08x latched=%08x pc=%08x\n",
                   write ? 'W' : 'R', labels[slot], a, video_addr[slot], current);
        return video_addr[slot];
    }
    if (write) {
        switch (reg) {
        case 0x000: name = "IOCR"; write_iocr(value); break;
        case 0x014:
            name = "IRQRQA";
            bank_a.status = (bank_a.status & ~value) | IOMD_IRQA_FORCE_BIT;
            sync_lines();
            break;
        case 0x068: name = "IRQMSKC"; bank_c.mask = value; break;
        case 0x074: name = "IRQRQD"; break; // RPCEmu leaves the event levels unchanged.
        case 0x078: name = "IRQMSKD"; bank_d.mask = value; sync_lines(); break;
        case 0x018: name = "IRQMSKA"; bank_a.mask = value; sync_lines(); break;
        case 0x028: name = "IRQMSKB"; bank_b.mask = value; sync_lines(); break;
        case 0x038: name = "FIQMSK"; bank_f.mask = value; sync_lines(); break;
        case 0x1e0: name = "VIDCR"; video_ctrl = value; break;
        // Status and request are read-only. Writes do not acknowledge an IRQ.
        case 0x1f0: name = "DMAST"; break;
        case 0x1f4: name = "DMARQ"; break;
        case 0x1f8: name = "DMAMSK"; bank_dma.mask = value; sync_lines(); break;
        case 0x080: name = "ROMCR0"; romctl[0] = value; break;
        case 0x084: name = "ROMCR1"; romctl[1] = value; break;
        case 0x088: name = "DRAMCR"; break; // Timing not simulated
        case 0x08c: name = "VREFCR"; vrefcr = value; break;
        case 0x0c4: name = "IOTCR"; iotcr = value; break;
        case 0x0c8: name = "ECTCR"; ectcr = value; break;
        case 0x0cc: name = "DMAEXT"; dmaext = value; break;
        case 0x090: name = "FSIZE"; break; // Diagnostic flyback uses a fixed rate
        }
    } else {
        switch (reg) {
        case 0x000: name = "IOCR"; value = read_iocr(); break;
        case 0x060: name = "IRQSTC"; value = bank_c.status; break;
        case 0x064: name = "IRQRQC"; value = pending(bank_c); break;
        case 0x068: name = "IRQMSKC"; value = bank_c.mask; break;
        case 0x070: name = "IRQSTD"; value = bank_d.status; break;
        case 0x074: name = "IRQRQD"; value = pending(bank_d); break;
        case 0x078: name = "IRQMSKD"; value = bank_d.mask; break;
        case 0x010: name = "IRQSTA"; value = bank_a.status; break;
        case 0x014: name = "IRQRQA"; value = pending(bank_a); break;
        case 0x018: name = "IRQMSKA"; value = bank_a.mask; break;
        case 0x020: name = "IRQSTB"; value = bank_b.status; break;
        case 0x024: name = "IRQRQB"; value = pending(bank_b); break;
        case 0x028: name = "IRQMSKB"; value = bank_b.mask; break;
        case 0x030: name = "FIQST"; value = bank_f.status; break;
        case 0x034: name = "FIQRQ"; value = pending(bank_f); break;
        case 0x038: name = "FIQMSK"; value = bank_f.mask; break;
        case 0x1e0: name = "VIDCR"; value = video_ctrl | 0x50; break;
        case 0x1f0: name = "DMAST"; value = bank_dma.status; break;
        case 0x1f4: name = "DMARQ"; value = pending(bank_dma); break;
        case 0x1f8: name = "DMAMSK"; value = bank_dma.mask; break;
        case 0x080: name = "ROMCR0"; value = romctl[0]; break;
        case 0x084: name = "ROMCR1"; value = romctl[1]; break;
        case 0x08c: name = "VREFCR"; value = vrefcr; break;
        case 0x094: name = "ID0"; value = 0xe7; break;
        case 0x098: name = "ID1"; value = 0xd4; break;
        case 0x09c: name = "VERSION"; value = 0; break;
        case 0x0c4: name = "IOTCR"; value = iotcr; break;
        case 0x0c8: name = "ECTCR"; value = ectcr; break;
        case 0x0cc: name = "DMAEXT"; value = dmaext; break;
        }
    }
    if (!name) {
        if (write) fprintf(stderr, "IOMD write data=%08x\n", data);
        stop(write ? "unsupported IOMD write" : "unsupported IOMD read", a);
    }
    static unsigned irq_cd_logs, timer_ack_logs;
    int cd = reg >= 0x060 && reg <= 0x078;
    int ack = write && reg == 0x014 && (value & 0x60);
    if (cd ? irq_cd_logs++ < 16 : ack ? timer_ack_logs++ < 8 : io_count++ < 32)
        printf("IOMD %c %s addr=%08x value=%02x pc=%08x lines=%u\n",
               write ? 'W' : 'R', name, a, (unsigned)value, current, (unsigned)(arm.event & 3));
    return value;
}

// Risc PC board input port, outside the IOMD register bank.
// Active-low buttons (6:4), VGA (0 clear), 16-bit sound (8 clear).
#define BOARD_INPUT 0x03310000u
static uint32_t board_input(void)
{
#ifdef ICEBIRD_HDMI
    if (rpc_realtime) return rpc_buttons();
#endif
    const uint32_t value = mouse.phase == DOWN ? 0x30 : 0x70;
    if (mouse.phase == DOWN && ++mouse.down_reads == 1)
        printf("%s guest read Select down value=30 pc=%08x steps=%llu\n", targets[paint.target], current, steps);
    if ((mouse.phase == UP || mouse.phase == DONE ||
         (mouse.phase == BLOCKED && mouse.released)) && ++mouse.up_reads == 1)
        printf("%s guest read Select up value=70 pc=%08x steps=%llu\n", targets[paint.target], current, steps);
    if (io_count++ < 32)
        printf("BOARD R BUTTONS addr=%08x value=%08x pc=%08x\n",
               BOARD_INPUT, value, current);
    return value;
}

// Both 64 MiB banks of an absent SIMM1 must respond to ROM sizing probes.
// Match RPCEmu's different fallback values for byte and word reads.
static int empty_simm(uint32_t a, int writing, unsigned width)
{
    if (a < RAM + rpc_ram_bytes || a >= RAM + RPC_RAM_MAX) return 0;
    unsigned long long *count = writing ? &empty_writes : &empty_reads;
    if ((*count)++ < 4)
        printf("SIMM1 empty %c%u addr=%08x pc=%08x\n",
               writing ? 'W' : 'R', width, a, current);
    return 1;
}

// ICEBIRD_WORD_FETCH: fetch.c dereferences the translated word directly.
static uint32_t sysreg[7] = { [0] = 0x4401a102, [1] = 0x70 };
static unsigned translations[3];

#ifdef ICEBIRD_HDMI
// The boot clock moves only on 100-instruction boundaries. In a tight
// T0LAT/T0LOW loop a taken back edge therefore has a fixed point: the
// same count is latched, the same byte loaded, and the same comparison
// made. Retire only complete additional laps up to the next tick.
unsigned rpc_boot_repeat(unsigned cycle,const uint32_t *page)
{
    rpc_batch.boot_poll=0;
    unsigned end=rpc_batch.boundary;
    if (!boot_timer.enabled || rpc_realtime || arm.event || rpc_batch.trace ||
        rpc_batch.reference || rpc_batch.old_burst || rpc_batch.no_native ||
        !arm.arch_v4 || !arm.stm_writeback_at_end ||
        cycle<2 || cycle==101 || cycle+4>end || end!=(cycle<100 ? 100u : 200u) ||
        rpc_batch.done!=cycle || boot_timer.latch_step+1!=steps ||
        (mmu && (translations[1]<6 || translations[2]<6)) ||
        timer_accesses<24 || timer_accesses>~0u-50u ||
        clocks[0].snapshot!=clocks[0].count) return cycle;

    uint32_t pc=boot_timer.pc;
    if ((pc&1023)>1008 || pc>arm.r15_mask-20 || PC!=pc+8 ||
        current!=pc+4 || pccache!=(pc>>10)) return cycle;
    const struct mapping *m=rpc_entry(pc,0);
    if (m->tag!=rpc_tag(pc) || m->base!=page) return cycle;
    const uint32_t *body=page+((pc>>2)&255);
    uint32_t store=body[0], load=body[1], cmp=body[2], branch=body[3];
    // AL STR[B] and LDR[B], immediate pre-index without writeback.
    // The loaded register cannot be a base. No repeated operation can
    // alter either effective address, the translation tables or access mode.
    unsigned rd=load>>12&15, rn1=store>>16&15, rn2=load>>16&15;
    if (store!=boot_timer.store || load!=last_op ||
        (store&0xff300000)!=0xe5000000 || (load&0xff300000)!=0xe5100000 ||
        rn1==15 || rn2==15 || rd==15 || rd==rn1 || rd==rn2 ||
        (store>>12&15)==15) return cycle;
    // CMP/TEQ with unshifted registers, followed by BEQ/BNE back to
    // the latch. A change of timer value must take the normal exit.
    unsigned rn=cmp>>16&15, rm=cmp&15;
    uint32_t compare=cmp&0xfff0fff0;
    if ((compare!=0xe1500000 && compare!=0xe1300000) || rn==15 || rm==15 ||
        (branch&0xefffffff)!=0x0afffffb) return cycle;
    uint32_t a=arm.reg[rn], b=arm.reg[rm];
    if ((a==b)!=(branch==0x0afffffb)) return cycle;
    if (compare==0xe1500000) arm_flags_sub(a,b,a-b);
    else arm_flags_logical(a^b);
    unsigned laps=(end-cycle)/4;
    timer_accesses+=2*laps;
    boot_timer.laps+=laps;
    rpc_batch.accelerated+=4*laps;
    cycle+=4*laps;
    rpc_instruction(pc+4,load,cycle-1);
    return cycle;
}
#endif

// A diagnostic translation must never touch a device, signal a fault or
// change the guest's fault registers, even for an invalid indirect pointer.
enum { PEEK = 3 };
static int plain_memory(uint32_t pa)
{
    return pa < ROM_WINDOW || pa - RAM < rpc_ram_bytes || pa - VRAM < 16*MIB;
}

#ifdef ICEBIRD_HDMI
static inline void mark_descriptor89(uint32_t pa)
{
    pa &= 0x1fffffffu;
    if (pa - RAM < rpc_ram_bytes || pa - VRAM < 16*MIB) {
        unsigned page = backing_page(pa);
        if (!(table_used[page]&1u)) {
            table_used[page] |= 1u;
            // A previously writable page just became a translation table.
            // Revoke direct stores through *all* existing RAM aliases.
            // VRAM always uses the tracked path, including its mirrors.
            if (pa >= RAM) revoke_writes(pa);
        }
    }
}
#endif

static uint32_t descriptor(uint32_t pa, unsigned kind)
{
    pa &= 0x1fffffffu;
    if (kind == PEEK && !plain_memory(pa)) return 0;
    if (pa >= RAM + rpc_ram_bytes) return 0;
#ifdef ICEBIRD_HDMI
    if (kind != PEEK) mark_descriptor89(pa);
#endif
    return *word(pa, 0);
}

#ifdef ICEBIRD_HDMI
#include "rpc_abort.h"
#endif
// Specialize the speculative read at compile time. PEEK and a tentative
// refill both use the same permission decoder as normal reads.
static inline __attribute__((always_inline))
uint32_t walk89(uint32_t va, unsigned kind, int privileged, int refill)
{
    if (!mmu) return va & 0x1fffffffu;
    uint32_t first=sysreg[2] | ((va >> 18) & 0x3ffc);
    uint32_t l1 = descriptor(first, kind);
    unsigned domain = (l1 >> 5) & 15, access = (sysreg[3] >> (2 * domain)) & 3;
    uint32_t l2 = 0, pa = 0, second = 0;
    unsigned ap = 0, fault = 0;
    int page = (l1 & 3) == 1;
    if (page) {
        second = (l1 & 0xfffffc00u) | ((va >> 10) & 0x3fc);
        l2 = descriptor(second, kind);
        if ((l2 & 3) == 1 || (l2 & 3) == 2) {
            unsigned bits = (l2 & 3) == 1 ? 16 : 12;
            uint32_t mask = (1u << bits) - 1;
            pa = (l2 & ~mask) | (va & mask);
            unsigned quarter = (va >> (bits - 2)) & 3;
            ap = (l2 >> (4 + quarter * 2)) & 3;
        } else fault = 7;
    } else if ((l1 & 3) == 2) {
        pa = (l1 & 0xfff00000u) | (va & 0xfffff);
        ap = (l1 >> 10) & 3;
    } else fault = 5;

    if (!fault && !(access & 1)) fault = page ? 11 : 9;
    if (!fault && access == 1) {
        unsigned sr = (sysreg[1] >> 8) & 3;
        int write = kind == 2;
        int allow = ap == 3 || (ap == 2 && (privileged || !write)) ||
                    (ap == 1 && privileged) ||
                    (!ap && !write && (sr == 2 || (sr == 1 && privileged)));
        if (!allow) fault = page ? 15 : 13;
    }
    if (kind == PEEK) {
        if (fault) return UINT32_MAX;
        pa &= 0x1fffffffu;
#ifdef ICEBIRD_HDMI
        // A failed probe must not even revoke a write grant. Only
        // commit the exact descriptors visited by a successful read.
        if (!refill || !plain_memory(pa)) return pa;
        mark_descriptor89(first);
        if (page) mark_descriptor89(second);
        kind=1; // retain the initial successful read diagnostics below
#else
        (void)refill;
        return pa;
#endif
    }
    const char *op = kind == 0 ? "fetch" : kind == 1 ? "read" : "write";
    if (fault) {
        sysreg[5] = (domain << 4) | fault;
        sysreg[6] = va;
#ifdef ICEBIRD_HDMI
        // An impossible 29-bit physical address passes through mapped_word's
        // existing uncached return. No data grant is filled on this path.
        if (kind==1 && rpc_half_abort(va,l1,l2)) return UINT32_MAX;
#endif
        fprintf(stderr, "MMU fault %s va=%08x fsr=%02x L1=%08x L2=%08x domain=%u AP=%u priv=%d\n",
                op, va, sysreg[5], l1, l2, domain, ap, memmode);
        stop("MMU fault", va);
    }
    pa &= 0x1fffffffu;
    if (translations[kind] < 6) {
        ++translations[kind];
        printf("MMU %s va=%08x pa=%08x L1=%08x L2=%08x\n", op, va, pa, l1, l2);
    }
    return pa;
}

#ifdef ICEBIRD_HDMI
__attribute__((section("rpc_memory_pc")))
#endif
static uint32_t physical_access(uint32_t va, unsigned kind, int privileged)
{
    return walk89(va,kind,privileged,0);
}

static inline uint32_t physical(uint32_t va, unsigned kind)
{
    return physical_access(va,kind,memmode);
}

#ifdef ICEBIRD_HDMI
// The only checked caller supplies the PA of an approved read quarter.
// Other misses walk the same translation and permission checks as the tracer.
// Uncached accesses return the physical address for the device decoder.
static inline __attribute__((always_inline))
uint32_t *mapped_access89(uint32_t va, unsigned kind, uint32_t *pa, int checked)
{
    struct mapping *m = rpc_entry(va, kind);
    uint32_t *saved = &mapped_pa[memmode][kind][m - mappings[kind]];
    uint32_t tag = rpc_tag(va);
    if ((m->tag & ~RPC_TRACKED) != tag) {
#ifdef RPC_READ_WAY
        // A slower C load should pay the miss cost only once when a
        // new page becomes hot. Swap both live pointers and physical
        // quarters on a hit. Generated A32 can read either way directly.
        if (kind==1 && !rpc_stream_active) {
            unsigned i=m-mappings[1];
            struct mapping *old=&mappings[RPC_READ_WAY][i];
            if (old->tag==tag) {
                if (__builtin_expect(rpc_probe.active,0)) ++rpc_probe.read_second;
                struct mapping tmp=*old;
                *old=*m;
                *m=tmp;
                uint32_t *other=&mapped_pa[memmode][RPC_READ_WAY][i];
                uint32_t base=*other;
                *other=*saved;
                *saved=base;
                *pa=base | (va&1023);
                return m->base+((va>>2)&255);
            }
        }
#endif
        uint32_t addr = checked ? *pa : physical(va, kind);
        // Only during the separate profiling interval. Count misses
        // reaching the shared memory path, not cached reads or JIT PCs.
        if (__builtin_expect(rpc_probe.active && kind==1,0)) {
            if (plain_memory(addr)) {
                ++rpc_probe.read_fill;
                if (m->tag&2) ++rpc_probe.read_conflict;
            } else ++rpc_probe.read_io;
        }
        if (!plain_memory(addr) || (kind == 2 && addr < ROM_WINDOW)) {
            *pa = addr;
            return NULL;
        }
#ifdef RPC_READ_WAY
        // Only a successful plain-memory read may displace a grant.
        // MMIO and gaps took the return above. Invalidate BOTH banks
        // and ALL rows on a CP15 or page-table change (invalidate_mappings).
        if (kind==1 && !rpc_stream_active && (m->tag&2)) {
            unsigned i=m-mappings[1];
            struct mapping *old=&mappings[RPC_READ_WAY][i];
            if (__builtin_expect(rpc_probe.active,0) && (old->tag&2))
                ++rpc_probe.read_replace;
            *old=*m;
            mapped_pa[memmode][RPC_READ_WAY][i]=*saved;
        }
#endif
        // Save only a direct RAM grant. Tables and all aliases of watched
        // pages lose the secondary tag in revoke_writes(). A fresh walk
        // above may itself have revoked the old permission. CP15 and
        // policy changes clear every row in both privilege banks.
        if (kind==2 && rpc_stream_active) {
            unsigned i=m-mappings[2];
            struct mapping *other=&mappings[RPC_WRITE_WAY][i];
            if ((m->tag&7u)==(2u|(unsigned)memmode)) {
                *other=*m;
                mapped_pa[memmode][RPC_WRITE_WAY][i]=*saved;
            } else if (other->tag==tag) other->tag=0;
        }
        *saved = addr & ~1023u;
        m->base = word(*saved, kind == 2);
        // The inline path requires an exact tag. Decide once at fill time
        // whether this store needs tracking, not on every word or byte.
        if (kind == 2 && (addr < RAM || table_used[backing_page(addr)] ||
                          watched[backing_page(addr)])) tag |= RPC_TRACKED;
        m->tag = tag;
    } else if (kind==2 && (m->tag&RPC_TRACKED) && *saved>=RAM &&
               !table_used[backing_page(*saved)] && !watched[backing_page(*saved)]) {
        // The last watch was detached or a previous store revoked it.
        m->tag=tag;
    }
    *pa = *saved | (va & 1023);
    return m->base + ((va >> 2) & 255);
}

static inline uint32_t *mapped_word(uint32_t va, unsigned kind, uint32_t *pa)
{
    return mapped_access89(va,kind,pa,0);
}
#include "rpc_load72.h"
#endif

// RPCEmu RPCSA: FDC37C665GT configuration, not active peripheral devices.
#define SIO_BASE 0x03010000u
#define SIO_INDEX 0x3f0u
#define SIO_DATA  0x3f1u
// RPCEmu parallel register model without a host printer or DMA.
struct lpt_state { uint8_t data, control, ecr, config_b; };
static uint8_t parallel_io(unsigned port, int write, uint8_t v)
{
    static struct lpt_state ports[2] = {
        { .control = 4, .ecr = 1 }, { .control = 4, .ecr = 1 }
    };
    static unsigned logs;
    unsigned n = (port & 0x100) ? 0 : 1;
    struct lpt_state *p = &ports[n];
    unsigned reg = port & 7;
    if (port & 0x400) {
        switch (reg) {
        case 0: // ECP FIFO drains immediately into the data latch.
            if (write) p->data = v;
            else v = 0;
            break;
        case 2: // SPP mode, FIFO always empty.
            if (write) p->ecr = (v & 0x1c) | 1;
            else v = p->ecr;
            break;
        case 3:
            if (write) p->config_b = v;
            else v = p->config_b;
            break;
        default: if (!write) v = 0; break; // includes read-only Config A
        }
    } else {
        switch (reg) {
        case 0:
            if (write) p->data = v;
            else v = p->data;
            break;
        case 1: if (!write) v = 0xd8; break; // idle bus
        case 2:
            if (write) p->control = v & 0x3f;
            else v = p->control;
            break;
        default: if (!write) v = 0xff; break;
        }
    }
    if (logs++ < 32)
        printf("LPT%u %c port=%03x value=%02x pc=%08x ecr=%02x\n",
               n+1, write ? 'W' : 'R', port, (unsigned)v, current, (unsigned)p->ecr);
    return v;
}

// Two detached 16550s. Transmission completes immediately. Only COM1
// drives the Risc PC serial interrupt, gated by OUT2 and the IOMD mask.
struct uart {
    uint8_t dll, dlm, ier, lcr, mcr, scr, fifo, tx_pending, overrun;
    uint8_t rx[16], head, count;
};
static unsigned uart_reason(const struct uart *u)
{
    if ((u->ier & 4) && u->overrun) return 6;
    if ((u->ier & 1) && u->count) return 4;
    if ((u->ier & 2) && u->tx_pending) return 2;
    return 1;
}

static uint8_t uart_io(unsigned port, int write, uint8_t v)
{
    static struct uart uart[2] = {{.dll=12}, {.dll=12}};
    static unsigned logs;
    unsigned n = port >= 0x3f8 ? 0 : 1;
    struct uart *u = &uart[n];
    unsigned reg = port & 7;
    int dlab = u->lcr & 0x80;
    if (write) {
        switch (reg) {
        case 0:
            if (dlab) { u->dll = v; break; }
            if (u->mcr & 0x10) {
                if (u->count == (u->fifo ? 16 : 1)) u->overrun = 1;
                else {
                    u->rx[(u->head + u->count) & 15] = v;
                    ++u->count;
                }
            }
            u->tx_pending = !!(u->ier & 2);
            break;
        case 1:
            if (dlab) { u->dlm = v; break; }
            if (!(v & 2)) u->tx_pending = 0;
            else if (!(u->ier & 2)) u->tx_pending = 1;
            u->ier = v & 15;
            break;
        case 2:
            if ((v & 2) || u->fifo != (v & 1))
                u->head = u->count = u->overrun = 0;
            u->fifo = v & 1;
            break;
        case 3: u->lcr = v; break;
        case 4: u->mcr = v & 31; break;
        case 7: u->scr = v; break;
        }
    } else {
        switch (reg) {
        case 0:
            if (dlab) v = u->dll;
            else if (u->count) {
                v = u->rx[u->head];
                u->head = (u->head + 1) & 15;
                --u->count;
            } else v = 0;
            break;
        case 1: v = dlab ? u->dlm : u->ier; break;
        case 2:
            v = uart_reason(u);
            if (v == 2) u->tx_pending = 0;
            if (u->fifo) v |= 0xc0;
            break;
        case 3: v = u->lcr; break;
        case 4: v = u->mcr; break;
        case 5:
            v = 0x60 | !!u->count | (u->overrun << 1);
            u->overrun = 0;
            break;
        case 6:
            v = (u->mcr & 0x10) ? ((u->mcr & 2) << 3) |
                ((u->mcr & 1) << 5) | ((u->mcr & 12) << 4) : 0;
            break;
        case 7: v = u->scr; break;
        }
    }
    if (!n) {
        if ((u->mcr & 8) && uart_reason(u) != 1) bank_b.status |= IOMD_IRQB_SERIAL;
        else bank_b.status &= ~IOMD_IRQB_SERIAL;
        sync_lines();
    }
    if (logs++ < 48)
        printf("COM%u %c port=%03x value=%02x pc=%08x dlab=%u IRQB=%02x\n",
               n+1, write ? 'W' : 'R', port, (unsigned)v, current,
               (unsigned)!!dlab, (unsigned)bank_b.status);
    return v;
}

static uint8_t superio(uint32_t a, int write, uint8_t v)
{
    static uint8_t regs[16] = {0x3b, 0x9e, 0xdc, 0x78, [6] = 0xff,
                               [13] = 0x65, [14] = 0x02};
    enum { NORMAL, KEY, CONFIG };
    static unsigned mode, index, logs;
    unsigned port = (a - SIO_BASE) >> 2;
#ifdef ICEBIRD_HDMI
    if (rpc_ide_port(port)) {
        if (write && mode == KEY) mode = NORMAL;
        if (write && mode == CONFIG) return 0;
        return rpc_ide_io(port,write,v);
    }
#endif
    if ((port & 0x6f8u) == 0x2f8u) {
        if (write && mode == KEY) mode = NORMAL;
        if (write && mode == CONFIG) return 0;
        return uart_io(port, write, v);
    }
    // Only the four 8-port groups at 278, 378, 678 and 778.
    if ((port & 0x2f8u) == 0x278u) {
        if (write && mode == KEY) mode = NORMAL;
        if (write && mode == CONFIG) return 0;
        return parallel_io(port, write, v);
    }
    if (port == 0x3f2 || port == 0x3f3 || port == 0x3f4 || port == 0x3f5 || port == 0x3f7) {
        if (write && mode == KEY) mode = NORMAL;
        if (write && mode == CONFIG) return 0;
        return floppy_io(port, write, v);
    }
    if (port != SIO_INDEX && port != SIO_DATA) {
        fprintf(stderr, "SuperIO %c port=%03x value=%02x pc=%08x\n",
                write ? 'W' : 'R', port, (unsigned)v, current);
        stop(write ? "unmapped write" : "unmapped read", a);
    }
    if (!write) {
        // RPCEmu's unimplemented FDC status ports fall back to zero.
        v = (port == SIO_DATA && mode == CONFIG) ? regs[index] : 0;
    } else if (mode != CONFIG) {
        if (port == SIO_INDEX && v == 0x55) ++mode;
        else mode = NORMAL;
    } else if (port == SIO_INDEX) {
        if (v == 0xaa) mode = NORMAL;
        else index = v & 15;
    } else {
        regs[index] = v;
    }
    if (logs < 48) {
        printf("SuperIO %c port=%03x value=%02x pc=%08x mode=%s index=%x\n",
               write ? 'W' : 'R', port, (unsigned)v, current,
               mode == CONFIG ? "config" : mode == KEY ? "key" : "normal", index);
        ++logs;
    }
    return v;
}

// RPCEmu mem.c drops writes in the 033a window ("Econet?").
// No device attached. Reads use its width-dependent physical defaults.
static int empty_033a(uint32_t a, int write, unsigned width, uint32_t *value)
{
    static unsigned logs;
    if ((a & 0xffff0000u) != 0x033a0000u) return 0;
    if (!write) *value = width == 8 ? 0xffu : 0;
    if (logs++ < 12)
        printf("IO033A empty %c%u addr=%08x value=%08x pc=%08x\n",
               write ? 'W' : 'R', width, a, *value, current);
    return 1;
}

// RPCEmu IOC banks 4/7 and EASI. All eight expansion slots are empty.
static int empty_podule(uint32_t a, int write, unsigned width, uint32_t *value)
{
    static unsigned seen;
    unsigned slot, easi = a >= 0x08000000u && a < 0x10000000u;
    if (easi) slot = (a >> 24) & 7;
    else {
        unsigned bank = (a >> 16) & 7;
        if (a - 0x03000000u >= 0x400000u || (bank != 4 && bank != 7)) return 0;
        slot = ((a >> 14) & 3) + (bank == 7 ? 4 : 0);
    }
    if (!write) *value = width == 8 ? 0xffu : easi ? 0xffffffffu : 0xffffu;
    unsigned bit = 1u << (slot + 8*easi + 16*(unsigned)write);
    if (!(seen & bit)) {
        seen |= bit;
        printf("PODULE empty %s slot=%u %c%u addr=%08x value=%08x pc=%08x\n",
               easi ? "EASI" : "IOC", slot, write ? 'W' : 'R', width, a, *value, current);
    }
    return 1;
}

// Pinned RPCEmu mem_phys_read32/8 fallbacks in the unpopulated 16 MiB
// between the ROM mirror and VRAM. Keep fetches and writes strict.
static int gap_read(uint32_t va, uint32_t pa, unsigned width, uint32_t *value)
{
    if (pa < ROM_WINDOW || pa >= VRAM) return 0;
    *value = width == 32 ? 0 : 0xff;
    if (++gap_reads <= 8)
        printf("GAP R%u va=%08x pa=%08x value=%08x pc=%08x\n",
               width, va, pa, *value, current);
    return 1;
}

uint32_t readmemfl(uint32_t a)
{
    uint32_t va = a, data;
#ifdef ICEBIRD_HDMI
    uint32_t *ptr = mapped_word(va, 1, &a);
    if (ptr) return *ptr;
    // The failed word never reaches Rd. arm_ldrh/arm_ldrsh discard the
    // value and arm_exec takes the abort after the instruction.
    if (a==UINT32_MAX) return 0;
#else
    a = physical(a, 1);
#endif
    if (a-FDC_DMA87 <= FDC_TC87-FDC_DMA87) return fdc_dma_read87(a) * 0x01010101u;
    if (gap_read(va, a, 32, &data)) return data;
    if (empty_033a(a, 0, 32, &data)) return data;
    if (empty_podule(a, 0, 32, &data)) return data;
    if (empty_simm(a, 0, 32)) return 0;
#ifdef ICEBIRD_HDMI
    if (a - SIO_BASE < 0x2000 && (a & 0xffc) == 0x7c0)
        return rpc_ide_data(0,0);
#endif
    if (a - SIO_BASE < 0x2000) return superio(a, 0, 0) * 0x01010101u;
    if (a == BOARD_INPUT) return board_input();
    return iomd_bank(a) ? io_access(a, 0, 0) : *word(a, 0);
}
static void video_write(uint32_t a, uint32_t v)
{
    static const char *const groups[] = {
        "PALETTE", "PALADDR", NULL, NULL, "BORDER", "CURSOR1", "CURSOR2",
        "CURSOR3", "H", "V", "STEREO", "SOUND", "EXTERNAL", "SYNTH", "CTRL", "DATA"
    };
    static const char *const timing[] = {
        "HCR", "HSWR", "HBSR", "HDSR", "HDER", "HBER", "HCSR", "HIR",
        "VCR", "VSWR", "VBSR", "VDSR", "VDER", "VBER", "VCSR", "VCER"
    };
    unsigned group = v >> 28, tag = v >> 24, slot = group << 4;
#ifdef ICEBIRD_HDMI
    if (group==8 || group==9 || group==11 || group==13 || group==14) rpc_clock_barrier(0);
#endif
    const char *name = groups[group];
    if (!name || ((group == 8 || group == 9) && (tag & 8)))
        stop("unknown VIDC20 command", v);
    if (group == 8 || group == 9) {
        name = timing[tag - (group == 8 ? 0x80 : 0x88)];
        slot = tag;
    }
    if (group == 10 || group == 11) slot = tag;
    if (group == 11) name = tag == 0xb0 ? "SFR" : tag == 0xb1 ? "SCR" : "SOUND";
    int ignored = (group == 1 && (v & 0x0fffff00)) ||
                  (group == 14 && (v & 0x0ff00000)) || (group == 11 && tag > 0xb1);
    display.writes++;
    if (group == 0 ? display.colours < 4 : display.controls++ < 64)
        printf("VIDC20 W %s addr=%08x value=%08x pc=%08x index=%u%s\n",
               name, a, v, current, display.index, ignored ? " ignored" : "");
    if (ignored) return;
    if (!group) {
        display.palette[display.index] = v;
        display.index = (display.index + 1) & 255;
        display.colours++;
        return;
    }
    display.raw[slot] = v;
    if (group == 11 && (display.raw[0xb1] & 2)) {
        unsigned clock = (display.raw[0xb1] & 1) ? 250000 : 176400;
        sd0.hz = clock / ((display.raw[0xb0] & 255) + 2);
    }
    switch (slot) {
    case 0x10: display.index = v & 255; break;
    case 0x83: display.bounds |= 1; break;
    case 0x84: display.bounds |= 2; break;
    case 0x93: display.bounds |= 4; break;
    case 0x94: display.bounds |= 8; break;
    }
}

void writememfl(uint32_t a, uint32_t v)
{
#ifdef ICEBIRD_HDMI
    uint32_t *ptr = mapped_word(a, 2, &a);
    if (ptr) {
        *ptr = v;
        track_store(a, v, 4);
        return;
    }
#else
    a = physical(a, 2);
#endif
    if (a-FDC_DMA87 <= FDC_TC87-FDC_DMA87) return; // :0 is write protected
    if (empty_033a(a, 1, 32, &v)) return;
    if (empty_podule(a, 1, 32, &v)) return;
    if (empty_simm(a, 1, 32)) return;
    if (a - SIO_BASE < 0x2000) {
#ifdef ICEBIRD_HDMI
        if ((a & 0xffc) == 0x7c0) {
            rpc_ide_data(1,v);
            return;
        }
#endif
        superio(a, 1, v >> ((a & 3) * 8));
        return;
    }
    if ((a & 0xffc00000u) == 0x03400000u) {
        video_write(a, v);
        return;
    }
    if (iomd_bank(a)) io_access(a, 1, v);
    else {
        *word(a, 1) = v;
        track_store(a, v, 4);
    }
}
// Pinned RPCEmu network podule byte decode. No card is installed.
static int empty_network(uint32_t a, int writing, unsigned value)
{
    static unsigned logs;
    if ((a & 0xfffff400u) != 0x0302b000u) return 0;
    if (logs++ < 12)
        printf("NET empty %c8 addr=%08x value=%02x pc=%08x\n",
               writing ? 'W' : 'R', a, value, current);
    return 1;
}

uint32_t readmemfb(uint32_t a)
{
    uint32_t va = a, data;
#ifdef ICEBIRD_HDMI
    uint32_t *ptr = mapped_word(va, 1, &a);
    if (ptr) return ((uint8_t *)ptr)[a & 3];
#else
    a = physical(a, 1);
#endif
    if (a-FDC_DMA87 <= FDC_TC87-FDC_DMA87) return fdc_dma_read87(a);
    if (gap_read(va, a, 8, &data)) return data;
    if (empty_033a(a, 0, 8, &data)) return data;
    if (empty_podule(a, 0, 8, &data)) return data;
    if (empty_network(a, 0, 0xff)) return 0xff;
    if (empty_simm(a, 0, 8)) return 0xff;
    if (a - SIO_BASE < 0x2000) return superio(a, 0, 0);
    if (a == BOARD_INPUT) return board_input();
    if (iomd_bank(a)) return io_access(a, 0, 0) & 0xff;
    return ((unsigned char *)word(a, 0))[a & 3];
}
void writememfb(uint32_t a, uint8_t v)
{
#ifdef ICEBIRD_HDMI
    uint32_t *ptr = mapped_word(a, 2, &a);
    if (ptr) {
        ((uint8_t *)ptr)[a & 3] = v;
        track_store(a, v, 1);
        return;
    }
#else
    a = physical(a, 2);
#endif
    uint32_t data = v;
    if (a-FDC_DMA87 <= FDC_TC87-FDC_DMA87) return; // :0 is write protected
    if (empty_033a(a, 1, 8, &data)) return;
    if (empty_podule(a, 1, 8, &data)) return;
    if (empty_network(a, 1, v)) return;
    if (empty_simm(a, 1, 8)) return;
    if (a - SIO_BASE < 0x2000) {
        superio(a, 1, v);
        return;
    }
    // RPCEmu mem.c ignores byte writes to the button port only.
    if (a == BOARD_INPUT) {
        static unsigned logged;
        if (logged < 8) {
            printf("BOARD W8 BUTTONS addr=%08x value=%02x pc=%08x ignored\n",
                   a, (unsigned)v, current);
            ++logged;
        }
        return;
    }
    if (iomd_bank(a)) io_access(a, 1, v);
    else {
        ((unsigned char *)word(a, 1))[a & 3] = v;
        track_store(a, v, 1);
    }
}
const uint32_t *getpccache(uint32_t a)
{
#ifdef ICEBIRD_HDMI
    uint32_t pa;
    uint32_t *ptr = mapped_word(a, 0, &pa);
    if (!ptr) stop("fetch outside memory", pa);
    return ptr;
#else
    uint32_t pa = physical(a, 0);
    if (pa >= ROM_WINDOW && !(pa - RAM < rpc_ram_bytes) && !(pa - VRAM < 16 * MIB))
        stop("fetch outside memory", pa);
    return word(pa, 0);
#endif
}
void mem_set_privilege(int priv)
{
#ifdef ICEBIRD_HDMI
    priv = !!priv; // privilege occupies exactly bit zero in each MMU tag
    if (priv != memmode) {
        pccache = UINT32_MAX;
        mappings = grants[priv];
    }
#endif
    memmode = priv;
}
#ifdef ICEBIRD_HDMI
#include "rpc_models.h"
#endif
static unsigned cp_count;

static unsigned cp_reg(uint32_t op)
{
    return (op >> 16) & 15;
}

uint32_t cp15_read(uint32_t op)
{
    unsigned reg = cp_reg(op);
#ifdef ICEBIRD_HDMI
    // Older ARM code may specify a nonzero CRm even for control reads.
    uint32_t mask = rpc_profile->cpu == CPUModel_SA110 ? 0x00e000ef : 0x00e000e0;
#else
    uint32_t mask = 0x00e000ef;
#endif
    if ((op & mask) || reg > 6 || reg == 4)
        stop("CP15 read", op);
    if (cp_count++ < 32)
        printf("CP15 R c%u value=%08x pc=%08x\n", reg, sysreg[reg], current);
    return sysreg[reg];
}

void cp15_write(uint32_t op, uint32_t value)
{
    unsigned reg = cp_reg(op), crm = op & 15, opc2 = (op >> 5) & 7;
    if (cp_count++ < 32)
        printf("CP15 W c%u value=%08x pc=%08x crm=%u opc2=%u\n",
               reg, value, current, crm, opc2);
    if (op & 0x00e00000) stop("CP15 opcode", op);
#ifdef ICEBIRD_HDMI
    if (rpc_profile->cpu != CPUModel_SA110) {
        // ARMv3 MCR c5/c6 flush or purge the TLB, leaving the readable
        // fault status and address intact. Purge conservatively flushes all.
        if (reg == 5 || reg == 6) {
            invalidate_mappings();
            return;
        }
        if (reg == 8 || reg == 15) stop("ARMv3 CP15 write", op);
        crm = 0;
    }
    // c7 cache maintenance cannot alter a translation. The fetch
    // pointer is still dropped below, its backing data is always live.
    if (reg == 1 || reg == 2 || reg == 3 || reg == 8)
        invalidate_mappings();
#endif
    if (reg == 7 || reg == 8) {
        // Invalidate the interpreter's fetch pointer.
        pccache = 0xffffffffu;
        return;
    }
    if (reg == 15 && crm == 1 && opc2 == 2) return; // clock switching
    if (crm || opc2) stop("CP15 selector", op);
    switch (reg) {
    case 1: {
        static unsigned mmu_logs;
        int trace_enable = (value & 1) && mmu_logs++ < 16;
        if (trace_enable)
            fprintf(stderr, "CP15 TTBR=%08x DACR=%08x\n", sysreg[2], sysreg[3]);
        // Little-endian, unaligned access. Only the SA-110 has a
        // separate instruction-cache bit and requires both 32-bit bits.
#ifdef ICEBIRD_HDMI
        if (rpc_profile->cpu != CPUModel_SA110) {
            // ARM710 boot sets c1 bit 10. Retain the guest bit without
            // inferring extra timing or cache behaviour. All other masks
            // and the S/R page permission calculation stay unchanged.
            unsigned allowed=rpc_profile->cpu==CPUModel_ARM710 ? 0x77du : 0x37du;
            if (value & ~allowed) stop("unsupported ARMv3 CP15 control", value);
        } else
#endif
        if ((value & 0x70) != 0x70 || (value & ~0x137du))
            stop("unsupported CP15 control", value);
        sysreg[1] = value;
        prog32 = !!(value & 0x10);
        if (!prog32 && ARM_MODE_32(arm.mode)) updatemode(arm.mode & 15);
        mmu = value & 1;
        if (trace_enable) printf("MMU enabled pc=%08x control=%08x\n", current, value);
        return;
    }
    case 2: sysreg[2] = value & ~0x3fffu; return;
    case 3: case 5: case 6: sysreg[reg] = value; return;
    default: stop("CP15 write", op);
    }
}
// Passive SWI tracing for the English 3.7 Paint task. Copy only fixed-size
// arguments, rechecking translations across page and subpage boundaries.
static int inspect(uint32_t va, void *dest, unsigned bytes)
{
    if (!va || bytes > UINT32_MAX - va) return 0;
    for (unsigned i = 0; i < bytes; ++i) {
        uint32_t pa = physical(va+i, PEEK);
        if (!plain_memory(pa)) return 0;
        ((uint8_t *)dest)[i] = *word(pa,0) >> (8*(pa & 3));
    }
    return 1;
}

static int guest_label(uint32_t addr, const char *label)
{
    char text[24];
    unsigned n = strlen(label);
    return n < sizeof text && inspect(addr,text,n+1) &&
           !strncasecmp(text,label,n) && (unsigned char)text[n] <= ' ';
}

// Window definition followed by the first icon. In the 3.7 Paint create
// template the title and the OK label are both indirected.
static int create_dialog(uint32_t addr)
{
    int32_t w[28];
    if (!inspect(addr,w,sizeof w) || w[21] < 1 ||
        !(w[14] & 0x100) || !guest_label(w[18],"Create new sprite") ||
        !(w[26] & 0x100) || !guest_label(w[27],"OK")) return 0;
    if (w[22] < 0 || w[24] > 1280 || w[23] < -1024 || w[25] > 0 ||
        w[24] <= w[22] || w[25] <= w[23]) return 0;
    paint.ox = (w[22]+w[24])/2;
    paint.oy = (w[23]+w[25])/2;
    return 1;
}

static void dialog_position(void)
{
    // RISC OS 3.7 writes the clipped visible area and scroll offsets back
    // into the OpenWindow block. OS units are 2 across and 4 up per pixel.
    int32_t b[7];
    paint.visible = 0;
    if (!inspect(paint.block,b,sizeof b) || (uint32_t)b[0] != paint.dialog) return;
    int64_t x = (int64_t)b[1] - b[5] + paint.ox;
    int64_t y = (int64_t)b[4] - b[6] + paint.oy;
    if (x < b[1] || x >= b[3] || y < b[2] || y >= b[4] ||
        x < 20 || x >= 1260 || y < 16 || y >= 1008) return;
    paint.x = x/2;
    paint.y = 255 - y/4;
    paint.visible = 1;
    printf("Paint dialog visible OK=%d,%d steps=%llu\n", paint.x, paint.y, steps);
}

// Observe OS_SpriteOp 42 in the calling task's mapping. Paint can move
// its sprite area, so acquire the header anew for each write. Mode 0 has
// 80 bytes per row here. Sprite coordinates start at the bottom left.
static int watch_pixel(void)
{
    uint32_t addr = arm.reg[2], x = arm.reg[3], y = arm.reg[4], h[15];
    if (x >= 640 || y >= 256 || !inspect(addr,h,sizeof h) ||
        !guest_label(addr+4,"newsprite") || h[4] != 19 || h[5] != 255 ||
        h[6] || h[7] != 31 || h[10] || h[8] != 60 || h[0] < 60+20480 ||
        addr > UINT32_MAX-h[0]) return 0;
    if (!draw.sprite_calls++)
        printf("Draw SpriteOp 42 xy=%u,%u colour=%u palette=%06x,%06x steps=%llu\n",
               x,y,arm.reg[5],h[11]>>8,h[13]>>8,steps);
    // The mono sprite's own palette is reversed relative to the VIDC.
    if ((h[11] >> 8) || (h[13] >> 8) != 0xffffff || arm.reg[5]) return 0;
    int sx = (int)x - mouse.tx, sy = 255 - (int)y - mouse.ty;
    if (draw.pixels && (sx != draw.sx || sy != draw.sy)) return 0;
    draw.sx = sx;
    draw.sy = sy;
    draw.byte_addr = addr + h[8] + (255-y)*80 + x/8;
    draw.bit = 1u << (x%8);
    uint8_t before;
    return inspect(draw.byte_addr,&before,1) && (before & draw.bit);
}

static void paint_swi(unsigned number)
{
    // The StrongARM RISC_OSLib veneers commonly use OS_CallASWIR12.
    if (number == 0x6f || number == 0x71)
        number = arm.reg[number == 0x6f ? 10 : 12] & ~0x20000u;
    if (number == 0x400df) {
        if (!paint.errors++) printf("Paint Wimp_ReportError steps=%llu\n", steps);
        return;
    }
    if (paint.resume || paint.errors) return;
    uint32_t block = arm.reg[1], h, icon[7];
    if (paint.target == PAINT_FILE && mouse.clicks < 2) return;
    switch (number) {
    case 0x400c0: // Wimp_Initialise
        if (paint.init || !guest_label(arm.reg[2],"Paint")) return;
        break;
    case 0x400c2: // Wimp_CreateIcon, indirect sprite on the right
        if (!paint.init || paint.icon || !inspect(block,icon,sizeof icon) ||
            icon[0] != UINT32_MAX || (icon[5] & 0x102) != 0x102 ||
            !guest_label(icon[6],"!paint")) return;
        break;
    case 0x400c1: // Wimp_CreateWindow
        if (paint.target < PAINT_BAR || (paint.target == PAINT_BAR && !mouse.pressed) ||
            paint.dialog || !create_dialog(block)) return;
        break;
    case 0x400c5: // Wimp_OpenWindow
        if (!paint.dialog || !inspect(block,&h,sizeof h) ||
            (h != paint.dialog && !paint.selected)) return;
        break;
    case 0x400c3: // Wimp_DeleteWindow
    case 0x400c6: // Wimp_CloseWindow
        if (paint.dialog && inspect(block,&h,sizeof h) && h == paint.dialog)
            paint.visible = 0;
        return;
    case 0x2e: // OS_SpriteOp in Paint's private area
        if (paint.target == STROKE && mouse.phase == DOWN &&
            arm.reg[0] == 0x22a && watch_pixel()) break;
        if (paint.target != PAINT_OK || !mouse.pressed || paint.selected) return;
        if (arm.reg[0] == 0x10f && !paint.created) {
            printf("Paint sprite request %ux%u mode=%08x steps=%llu\n",
                   arm.reg[4], arm.reg[5], arm.reg[6], steps);
            if (!guest_label(arm.reg[2],"newsprite")) return;
            paint.width = arm.reg[4];
            paint.height = arm.reg[5];
            paint.sprite_mode = arm.reg[6];
            paint.area = block;
            paint.name = arm.reg[2];
        } else if (arm.reg[0] != 0x118 || !paint.created ||
                   block != paint.area || arm.reg[2] != paint.name) return;
        break;
    default:
        return;
    }
    paint.resume = current + 4;
    paint.mode = arm.mode;
    paint.call = number;
    paint.block = block;
}

static void paint_return(void)
{
    paint.resume = 0;
    if (arm.reg[cpsr] & VFLAG) {
        ++paint.errors;
        printf("Paint SWI error number=%05x steps=%llu\n", paint.call, steps);
        return;
    }
    switch (paint.call) {
    case 0x400c0:
        paint.init = 1;
        printf("Paint task initialised steps=%llu\n", steps);
        break;
    case 0x400c2:
        paint.icon = 1;
        printf("Paint icon created steps=%llu\n", steps);
        break;
    case 0x400c1:
        paint.dialog = arm.reg[0];
        printf("Paint Create new sprite handle=%08x steps=%llu\n", paint.dialog, steps);
        break;
    case 0x400c5: {
        uint32_t h;
        if (!inspect(paint.block,&h,sizeof h)) return;
        if (h == paint.dialog) dialog_position();
        else if (paint.selected && ++paint.opens == 1)
            printf("Paint window opened after sprite steps=%llu\n", steps);
        break;
    }
    case 0x2e:
        if (paint.selected) {
            uint8_t after;
            if (inspect(draw.byte_addr,&after,1) && !(after & draw.bit))
                ++draw.sprite_changes;
        } else if (!paint.created) {
            paint.created = 1;
            paint.created_frame = frame_edges;
            printf("Paint sprite created %ux%u name=newsprite steps=%llu\n",
                   paint.width, paint.height, steps);
        } else {
            paint.selected = 1;
            printf("Paint sprite selected steps=%llu\n", steps);
        }
        break;
    }
}

#ifdef ICEBIRD_HDMI
static void rpc_reserve_report(const char *phase);
#include "rpc_memory_trace.h"
// Bounded, read-only view of the error block supplied by Wimp_ReportError.
static void rpc_wimp_report(uint32_t address)
{
    uint32_t number;
    if (address > UINT32_MAX-256 || !inspect(address,&number,4)) return;
    char msg[161];
    unsigned n = 0;
    while (n < sizeof msg - 1) {
        uint8_t c;
        if (!inspect(address+4+n,&c,1) || c < 32) break;
        msg[n++] = c < 127 ? (char)c : '?';
    }
    msg[n] = 0;
    printf("Wimp error %08x %s\n",number,msg);
    if (number==0x101 || number==0x201) rpc_reserve_report("error");
}
#endif

// Count direct Wimp attempts (including X forms), never assume success.
// Keep diagnostics out of the hot guest exception path.
static __attribute__((noinline)) void rpc_swi_monitor(unsigned number)
{
    const char *name = NULL;
#ifdef ICEBIRD_HDMI
    // Record mode requests separately from the VIDC mode actually latched.
    // These are pre-call arguments. Do not follow guest pointers or modify SWIs.
    if (rpc_multisync && (number==0x3f || (number==0x65 &&
                                          (arm.reg[0]==0 || arm.reg[0]==3)))) {
        static unsigned checks, requests;
        if ((number==0x3f ? checks++ : requests++)<64)
            printf("Guest %s r0=%08x r1=%08x pc=%08x steps=%llu\n",
                   number==0x3f ? "OS_CheckModeValid" : "OS_ScreenMode",
                   arm.reg[0],arm.reg[1],current,steps);
    }
#endif
    if (desktop.consumed > RETURN_MAKE || wimp_init) {
        const char *event = NULL;
        if (number == 0x05 && ++desktop.cli == 1) event = "OS_CLI";
        if (number == 0x06 && (arm.reg[0] & 255) == 19 && ++desktop.wait_sync == 1)
            event = "OS_Byte19";
        if (number == 0x400df) {
            if (++desktop.errors == 1) event = "Wimp_ReportError";
#ifdef ICEBIRD_HDMI
            if (desktop.errors <= 8) rpc_wimp_report(arm.reg[0]);
#endif
        }
        if (event) printf("Desktop %s pc=%08x steps=%llu\n", event, current, steps);
    }
    if (paint.target != APPS_ICON && mouse.phase != DONE && mouse.phase != BLOCKED)
        paint_swi(number);
    if (paint.target == APPS_ICON && mouse.pressed) {
        if (number == 0x400c1 && ++mouse.creates == 1)
            printf("Apps Wimp_CreateWindow pc=%08x steps=%llu\n", current, steps);
        if (number == 0x400c5 && ++mouse.opens == 1)
            printf("Apps Wimp_OpenWindow pc=%08x steps=%llu\n", current, steps);
    }
    switch (number) {
    case 0x400c0: if (++wimp_init == 1) name = "Initialise"; break;
    case 0x400c7: if (++wimp_poll == 1) name = "Poll"; break;
    case 0x400e1: if (++wimp_idle == 1) name = "PollIdle"; break;
    }
    if (name)
        printf("Wimp_%s first call pc=%08x steps=%llu\n", name, current, steps);
#ifdef ICEBIRD_HDMI
    if (name && (number==0x400c7 || number==0x400e1) &&
        wimp_poll+wimp_idle==1 && boot_timer.start_tick)
        boot_timer.first_poll_tick=rpc_now();
#endif
    if (desktop.consumed > RETURN_MAKE && (number == 0x400c7 || number == 0x400e1) &&
        wimp_poll + wimp_idle == 1)
        checkpoint("poll");
}

static inline void rpc_swi_observe(uint32_t op)
{
    unsigned number = (op & 0xffffffu) & ~0x20000u;
#ifdef ICEBIRD_HDMI
    rpc_memory_swi(number);
    // Include all Wimp calls (and X variants), CLI, Byte, mode
    // diagnostics and the full set of calls during Paint tracing.
    if (number==5 || number==6 || (number>>8)==0x400 ||
        (rpc_multisync && (number==0x3f || number==0x65)) ||
        (paint.target!=APPS_ICON && mouse.phase!=DONE && mouse.phase!=BLOCKED))
#endif
        rpc_swi_monitor(number);
}

static __attribute__((noinline)) void rpc_swi_record(uint32_t op)
{
    if (++swi_entries == 1) {
        first_swi_resume = current + 4;
        first_swi_mode = arm.mode;
        watch_first_swi = 1;
    }
    if (swi_entries <= 12)
        printf("SWI entry=%u number=%06x pc=%08x r0=%08x r1=%08x r2=%08x r3=%08x cpsr=%08x\n",
               swi_entries, op & 0xffffffu, current, arm.reg[0], arm.reg[1],
               arm.reg[2], arm.reg[3], arm.reg[16]);
    swi_pending = 1;
}

#ifdef ICEBIRD_HDMI
#include "rpc_fluid88.h"
int rpc_midi_gate88(uint32_t op)
{
    return rpc_midi_swi88(&midi_g,op,arm.reg,cpsr,rpc_midi_send88,NULL);
}
#endif
// Keep all other SWIs on the complete guest exception path.
int opSWI(uint32_t op)
{
#ifdef ICEBIRD_HDMI
    if (rpc_midi_direct88(op)) return 0;
#endif
    rpc_swi_observe(op);
    rpc_swi_record(op);
    exception(SUPERVISOR, 0x0c, 4);
    return 0;
}
// No external FPA fitted. Let guest software handle the missing coprocessor.
void fpaopcode(uint32_t op)
{
    if (++fpa_traps == 1) {
        fpa_resume = current + 4;
        fpa_mode = arm.mode;
        watch_fpa = 1;
    }
    if (fpa_traps <= 12)
        printf("FPA trap=%u op=%08x pc=%08x mode=%02x vector=00000004\n",
               fpa_traps, op, current, arm.mode);
    fpa_pending = 1;
    arm_exception_undefined();
}
int debugger_bad_mode(uint32_t mode, uint32_t pc) { stop("CPU mode", mode); }
#ifdef ICEBIRD_HDMI
#include "rpc_cp8_87.h"
#endif
void debugger_exception_hook(uint32_t mode, uint32_t vector, uint32_t pc)
{
#ifdef ICEBIRD_HDMI
    // After the first twelve vectors there is no fetch diagnostic to
    // print. Keep any existing first-return or Paint watch armed.
    if (mode == SUPERVISOR && vector == 0x0c && swi_pending &&
        swi_entries > 12 && !paint.resume) {
        swi_pending = 0;
        return;
    }
    if (mode == UNDEFINED && vector == 8 && fpa_pending && fpa_traps > 12) {
        fpa_pending = 0;
        return;
    }
    rpc_batch.trace = 1;
    rpc_batch.boundary = 0;
    if (mode==ABORT && vector==0x14 && (arm.event&0x40) && rpc_abort.pending) {
        rpc_abort.pending=0;
        ++rpc_abort.deliveries;
        return;
    }
    if (mode==UNDEFINED && vector==8 && !fpa_pending && rpc_cp8_probe87()) return;
#endif
    // RPCEmu passes vector + 4 before switching modes and saving LR/SPSR.
    if (mode == UNDEFINED && vector == 8 && fpa_pending) return;
    if (mode == SUPERVISOR && vector == 0x0c && swi_pending) return;
    if (mode == FIQ && vector == 0x20 && (arm.event & 2) &&
        (pending(bank_f) & IOMD_FIQ_FLOPPY_DMA_REQUEST)) {
        ++fdc.fiqs;
        return;
    }
    if (mode == IRQ && vector == 0x1c && (arm.event & 1)) {
        if (++irq_entries <= 12)
            printf("IRQ entry=%u vector=00000018 pc=%08x pending A=%02x B=%02x DMA=%02x D=%02x cpsr=%08x\n",
                   irq_entries, current, pending(bank_a), pending(bank_b),
                   pending(bank_dma), pending(bank_d), arm.reg[16]);
        return;
    }
    printf("Exception mode=%x hook=%08x cpsr=%08x\n", mode, vector, arm.reg[16]);
    stop("exception vector", vector);
}
#ifdef ICEBIRD_HDMI
// Same pre-vector side effects as opSWI + exception. Neither hook
// writes the guest registers. Even the first traced call uses both.
void rpc_swi_prepare(uint32_t op)
{
    rpc_swi_observe(op);
    // Fuse the bookkeeping done by rpc_swi_record and the SWI branch of
    // debugger_exception_hook. Test Paint AFTER observing the call. Until
    // call 12, on counter wrap or with a pending Paint return use both
    // complete hooks. Keep all other trace/boundary state unchanged.
    if (__builtin_expect(swi_entries>=12 && swi_entries!=UINT32_MAX && !paint.resume,1)) {
        ++swi_entries;
        swi_pending=0;
        return;
    }
    rpc_swi_record(op);
    debugger_exception_hook(SUPERVISOR,0x0c,arm.reg[15]);
}
#endif
void debugger_after_instruction(uint32_t pc, uint32_t op) {}
void debugger_memory_access(uint32_t a, uint32_t size, int write, uint32_t val) {}
static __attribute__((cold,noinline)) void trace_instruction(uint32_t pc, uint32_t op)
{
    if (fpa_pending) {
        fpa_pending = 0;
        if (fpa_traps <= 12)
            printf("FPA fetch pc=%08x op=%08x lr=%08x mode=%02x\n",
                   pc, op, arm.reg[14], arm.mode);
    }
    if (watch_fpa && pc == fpa_resume && arm.mode == fpa_mode) {
        watch_fpa = 0;
        printf("FPA first resume pc=%08x r4=%08x mode=%02x\n", pc, arm.reg[4], arm.mode);
    }
    if (swi_pending) {
        swi_pending = 0;
        if (swi_entries <= 12)
            printf("SWI fetch pc=%08x op=%08x lr=%08x spsr=%08x\n",
                   pc, op, arm.reg[14], arm.spsr[SUPERVISOR]);
    }
    if (watch_first_swi && pc == first_swi_resume && arm.mode == first_swi_mode) {
        watch_first_swi = 0;
        printf("SWI first resume pc=%08x r0=%08x cpsr=%08x\n", pc, arm.reg[0], arm.reg[16]);
    }
    if (pc == 0x18 && irq_entries != irq_fetch_logged && irq_entries <= 12 &&
        arm.mode == (0x10 | IRQ)) {
        irq_fetch_logged = irq_entries;
        printf("IRQ fetch pc=%08x op=%08x lr=%08x spsr=%08x\n",
               pc, op, arm.reg[14], arm.spsr[IRQ]);
    }
    if (steps < 16) printf("%06llu PC=%08x OP=%08x\n", steps, pc, op);
}

#ifdef ICEBIRD_HDMI
// This is the complete no-work case of tick_timers() in live mode.
// Host input, real-time clock sync and PCM delivery happen between batches.
// The bootstrap still runs both 100-step ticks, as does a pending device.
int rpc_devices_idle(void)
{
    return rpc_realtime && rpc_pcm_live && !keyboard.ready_ticks && !keyboard.reply_ticks &&
           !desktop.pending && (!desktop.started || desktop.cancelled || desktop.consumed >= DESKTOP_BYTES) &&
           !rpc_hid.count && rpc_hid.index == rpc_hid.length && rpc_hid.release_next >= RPC_CODES &&
           !fdc.ticks && !rpc_ide.busy;
}

// Only exceptional instructions need the tracer. Arm the next fetch from
// debugger_exception_hook and retain tracing through the first SWI/FPA return.
void rpc_boundary(uint32_t pc, uint32_t op, unsigned cycle)
{
    rpc_batch.boot_poll=0;
    if (cycle == 100 || (!cycle && rpc_batch.completed)) tick_timers();
    if (rpc_batch.trace) {
        if (paint.resume && pc == paint.resume && arm.mode == paint.mode) paint_return();
        trace_instruction(pc, op);
        rpc_rma_return71(pc,op);
        rpc_batch.trace = steps < 15 || watch_fpa || watch_first_swi || paint.resume || add71.resume;
    }
    rpc_batch.boundary = rpc_batch.trace ? 0 : (cycle < 100 ? 100 : 200);
}
#else
int debugger_instruction_hook(uint32_t pc, uint32_t op)
{
    static unsigned tick_phase;
    if (paint.resume && pc == paint.resume && arm.mode == paint.mode) paint_return();
    if (tick_phase == 100) {
        tick_timers();
        tick_phase = 0;
    }
    ++tick_phase;
    if (fpa_pending || swi_pending || watch_fpa || watch_first_swi ||
        pc == 0x18 || steps < 16)
        trace_instruction(pc, op);
    current = pc;
    last_op = op;
    steps++;
    return 0;
}
#endif

static void load_rom(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    size_t n = fread(image, 1, ROMSIZE, f);
    if ((n != 2*MIB && n != 4*MIB && n != ROMSIZE) ||
        fgetc(f) != EOF || ferror(f))
        fatal("Expected one raw little-endian 2, 4 or 8 MiB ROM\n");
    fclose(f);
    for (size_t i = n; i < ROMSIZE; i += n)
        memcpy((char *)image + i, image, n);
    printf("ROM: %zu MiB\n", n / MIB);
}

#ifdef ICEBIRD_HDMI
#include "rpc_store_stats.h"
#include "hdmi.h"
#include "rpc_boot.h"
#include "rpc_upgrade.h"
#include "rpc_speed.h"
#include "rpc_menu.h"
#include "rpc_ramtest.h"
#include "test_mmu.h"
#include "test_ide.h"
#endif

int main(int argc, char **argv)
{
    static const uint32_t test[] = {
        0xe3a00028, 0xe2800002, // r0 = 40 + 2
        0xe3a01201, 0xe5810000, // store to RAM
        0xe5912000, 0xe3a03402, // reload, r3 = VRAM
        0xe5832000, 0xe5934000, // copy to VRAM, reload
        0xee105f10,             // MRC p15,0,r5,c0,c0,0
        0xeafffffe              // spin
    };
#ifdef ICEBIRD_HDMI
    if (argc > 1 && !strncmp(argv[1], "--menu-", 7)) return rpc_menu(argc,argv);
    if (argc > 1 && (!strcmp(argv[1], "--reference") ||
                     !strcmp(argv[1], "--burst") || !strcmp(argv[1], "--decoded"))) {
        rpc_batch.reference = !strcmp(argv[1], "--reference");
        rpc_batch.old_burst = !strcmp(argv[1], "--burst");
        rpc_batch.no_native = !strcmp(argv[1], "--decoded");
        argv[1] = argv[0];
        ++argv; --argc;
    }
    if (rpc_select_cpu(getenv("RISCPC_CPU"))) return 1;
    if (argc==2 && !strcmp(argv[1],"--ram-test")) return rpc_ram_test();
    if (argc==3 && !strcmp(argv[1],"--check-profile")) return rpc_profile_check(argv[2]);
    if (argc == 2 && !strcmp(argv[1], "--benchmark")) {
        if (rpc_profile->cpu != CPUModel_SA110) {
            fputs("The SA-110 benchmark requires RISCPC_CPU=SA110\n",stderr);
            return 1;
        }
        return rpc_benchmark();
    }
#endif
    int self = argc == 2 && !strcmp(argv[1], "--selftest");
#ifdef ICEBIRD_HDMI
    int simulate = argc == 3 && !strcmp(argv[1], "--simulate");
    if (argc == 3 && !strcmp(argv[1], "--simulate-vga")) simulate = 2;
    int mono = 0, noboot = 0;
    const char *hd4 = NULL, *hd5 = NULL;
    int vga_test = argc == 2 && !strcmp(argv[1], "--vga-test");
    int chart = argc == 2 && !strcmp(argv[1], "--colours");
    if (argc == 2 && !strcmp(argv[1], "--sound-test")) chart = 2;
    int frame_test = argc == 2 && !strcmp(argv[1], "--frame-test");
    if (argc == 4 && !strcmp(argv[1],"--upgrade-ide"))
        return rpc_upgrade(argv[2],argv[3]);
    if ((argc == 3 || argc == 4) && !strcmp(argv[1],"--check-ide"))
        return rpc_check_ide(argv[2],argc == 4 ? argv[3] : NULL);
    if (simulate) { ++argv; --argc; }
    else if (!self && !vga_test && !chart && !frame_test) {
        int arg = 1;
        while (arg < argc-1) {
            const char *opt = argv[arg++];
            if (!strcmp(opt,"--mono")) mono = 1;
            else if (!strcmp(opt,"--uk")) rpc_uk = 1;
            else if (!strcmp(opt,"--no-boot")) noboot = 1;
            else if (!strcmp(opt,"--hd4") && !hd4 && arg < argc-1) hd4 = argv[arg++];
            else if (!strcmp(opt,"--hd5") && !hd5 && arg < argc-1) hd5 = argv[arg++];
            else { arg = argc; break; }
        }
        if (arg != argc-1 || argv[arg][0] == '-' || !argv[arg][0] ||
            (!hd4 && (hd5 || noboot)) || (hd4 && !hd4[0]) || (hd5 && !hd5[0])) {
            fprintf(stderr, "Usage: %s [--reference|--burst|--decoded] [--uk] [--mono] [--hd4 writable.hdf "
                    "[--hd5 readonly.hdf] [--no-boot]] ROM | --selftest | --colours | "
                    "--sound-test | --benchmark | --ram-test | --check-ide HD4 [HD5] | --upgrade-ide OLD NEW\n", argv[0]);
            return 1;
        }
        if (!rpc_select_ram(getenv("RISCPC_RAM_MB"))) {
            fprintf(stderr, "RISCPC_RAM_MB must be 128 or 256\n");
            return 1;
        }
        if (rpc_ram_bytes==RPC_RAM_MAX && !rpc_room_for_256()) return 1;
        argv += arg-1;
        argc = 2;
    }
#endif
    unsigned long limit = 10000000;
    if (argc == 3 && strcmp(argv[1], "--selftest") && argv[2][0] &&
        strspn(argv[2], "0123456789") == strlen(argv[2]))
        limit = strtoul(argv[2], NULL, 10);
    else if (argc != 2) limit = 0;
    if (!limit || limit > 4000000000UL || limit % 200) {
        fprintf(stderr, "Usage: %s --selftest | ROM [steps (200..4000000000 in multiples of 200)]\n", argv[0]);
        return 1;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    image = calloc(1, ROM_WINDOW);
    main_ram = calloc(1, rpc_ram_bytes);
    video = calloc(1, 2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
#ifdef ICEBIRD_HDMI
    if (vga_test || chart) {
        static uint32_t frame[VGA_WORDS];
        if (vidc_vga_selftest() || vidc_vga(frame) != 8) fatal("VGA fixture failed\n");
        if (chart) {
            puts("RiscPC v0.0.89 / 640x480 / 256-colour HDMI test. No guest ROM.");
            return hdmi_run(0,chart);
        }
        if (isatty(STDOUT_FILENO)) fatal("Redirect the VGA test frame\n");
        return fwrite(frame,sizeof frame,1,stdout) != 1;
    }
    if (frame_test) {
        static uint32_t frame[IB_WORDS];
        if (isatty(STDOUT_FILENO) || vidc_frame_selftest() || vidc_frame(frame) != 1)
            fatal("Frame test needs redirected output and valid VIDC data\n");
        return fwrite(frame,sizeof frame,1,stdout) != 1;
    }
#endif
    memset(slow, 0xff, sizeof slow);
    if (self) memcpy(image, test, sizeof test);
    else load_rom(argv[1]);
    memcpy((char *)image + ROMSIZE, image, ROMSIZE);
#ifdef ICEBIRD_HDMI
    if (!self && rpc_check_rom()) return 1;
#endif
    arm_init();
#ifdef ICEBIRD_HDMI
    rpc_reset_cpu();
#else
    prog32 = 1;
    arm_reset(CPUModel_SA110);
#endif
    debugger_hook_active = 1;
#ifdef ICEBIRD_HDMI
    const char *legacy=getenv("RISCPC_LEGACY_FLYBACK");
    rpc_legacy_flyback74=legacy && !strcmp(legacy,"1");
    printf("Icebird89 RX_KiB=%u Fast320=auto MIDI=OSD Write4=OSD\n",RPC_PROBE_BYTES/1024u);
    printf("RiscPC v0.0.89 / RPCEmu %s / %u MiB RAM / 2 MiB VRAM / HDMI\n",
           rpc_profile->label, rpc_ram_bytes / MIB);
    printf("CPU decoder=%s\n",rpc_engine());
#ifdef RPC_CHAIN76
    puts("JIT77 edges=0 chain=76");
#else
    printf("JIT77 edges=%d chain=77\n",rpc_edges77());
#endif
#ifdef RPC_CHAIN77
    puts("JIT78 tier=0");
#else
    puts("JIT78 tier=1");
#endif
#ifdef RPC_BASE78
    puts("JIT79 active=0");
#else
    puts("JIT79 active=1");
    const char *meter79=getenv("RISCPC_PROFILE79");
    rpc_profile79=meter79 && !strcmp(meter79,"1");
    printf("Meter79 enabled=%u\n",rpc_profile79);
#endif
#ifdef RPC_HOT80
    puts("JIT80 active=1");
    const char *trace80=getenv("RISCPC_PROFILE80");
    rpc_profile80=trace80 && !strcmp(trace80,"1");
#else
    puts("JIT80 active=0");
#endif
#ifdef RPC_V86
    printf("JIT86 active=1 dispatch=%u length=%u motion=1\n",
#ifdef RPC_DISPATCH86
           1u,
#else
           0u,
#endif
#ifdef RPC_LENGTH86
           1u);
#else
           0u);
#endif
#else
    puts("JIT86 active=0 dispatch=0 length=0 motion=0");
#endif
#ifdef RPC_V85
    printf("JIT85 active=1 cache=%u dispatch=%u carry=%u\n",
#ifdef RPC_CACHE85
           1u,
#else
           0u,
#endif
#ifdef RPC_DISPATCH85
           1u,
#else
           0u,
#endif
#ifdef RPC_CARRY85
           1u);
#else
           0u);
#endif
#else
    puts("JIT85 active=0 cache=0 dispatch=0 carry=0");
#endif
#ifdef RPC_V84
    printf("JIT84 active=1 carry=%u tail=%u motion=1\n",
#ifdef RPC_NO_CARRY84
           0u,
#else
           1u,
#endif
#ifdef RPC_TAIL84
           1u);
#else
           0u);
#endif
#else
    puts("JIT84 active=0 carry=0 tail=0 motion=1");
#endif
#ifdef RPC_V83
#ifdef RPC_WATCH83
    puts("JIT83 active=1 video_watch=1");
#else
    puts("JIT83 active=1 video_watch=0");
#endif
#else
    puts("JIT83 active=0 video_watch=0");
#endif
#ifdef RPC_V82
    puts("JIT82 active=1");
#else
    puts("JIT82 active=0");
#endif
#ifdef RPC_V81
    puts("JIT81 active=1");
#else
    puts("JIT81 active=0");
#endif
    if (!self) {
        // ROM has been fully loaded and mirrored. Physical ROM has no
        // writable guest mappings. Synthetic tests leave the pointer null.
        if (!simulate) {
            rpc_rom_base=image; rpc_rom_bytes=ROM_WINDOW;
            watch_ram=1;
        }
        if (fdc_mount87(getenv("RISCPC_FLOPPY87"))) return 1;
        if (hd4 && rpc_ide_open(hd4,hd5)) { fdc_close87(); return 1; }
        const char *monitor=getenv("RISCPC_MONITOR");
        rpc_multisync = monitor && !strcmp(monitor,"1");
        configure_machine(mono || simulate == 1,rpc_ide_count(),noboot);
        printf("Keyboard %s\n",rpc_uk ? "UK (raw)" : "DE (UK ROM)");
        desktop.enabled = 1;
        puts("Waiting for Wimp or a recognised Supervisor prompt");
        int rc = hdmi_run(simulate,0);
        fdc_close87();
        if (hd4 && rpc_ide_close()) return 1;
        return rc;
    }
#else
    puts("Icebird v0.0.39 / RPCEmu SA-110 / 128 MiB RAM / 2 MiB VRAM");
#endif
    const char *autostart = getenv("ICEBIRD_DESKTOP");
    const char *apps = getenv("ICEBIRD_APPS");
    const char *launch = getenv("ICEBIRD_PAINT");
    const char *drawing = getenv("ICEBIRD_DRAW");
    draw.line_only = drawing && !strcmp(drawing, "line");
    draw.enabled = !self && drawing && (draw.line_only || !strcmp(drawing, "1"));
    paint.enabled = draw.enabled || (!self && launch && !strcmp(launch, "1"));
    if (paint.enabled || (!self && apps && !strcmp(apps, "1"))) {
        mouse.phase = WAITING;
        // Only this test seeds the otherwise blank, volatile PCF8583.
        // Logical CMOS byte 194 maps to 0x12, checksum is 1 + data sum.
        bus.ram[0x12] = 2;
        bus.ram[0x3f] = 1 + bus.ram[0x12];
        puts("Apps waiting for icon bar, temporary MouseStep=2");
        if (paint.enabled) puts("Paint waiting for Apps, double-click and new sprite");
        if (draw.enabled) printf("Draw waiting for editor, goal=%s\n",
                                 draw.line_only ? "diagonal" : "diagonal + ICEBIRD");
    }
    desktop.enabled = mouse.phase != OFF || (!self && autostart && !strcmp(autostart, "1"));
    if (desktop.enabled) puts("Desktop waiting for 640x256 Supervisor prompt");
    unsigned long long prev_writes = 0;
    unsigned prev_words = 0;
    unsigned batches = self ? 1 : limit / 200;
    for (unsigned i = 0; i < batches; ++i) {
        if (arm_exec() != 200) stop("early return", current);
        unsigned shot_interval = steps <= 500000000 ? 100000000 : 500000000;
        if (steps < limit && steps % shot_interval == 0 && display.writes)
            checkpoint(NULL);
        if (desktop.enabled && steps % 1000000 == 0)
            desktop_probe();
        unsigned interval = steps <= 100000000 ? 5000000 : 25000000;
        if (steps == 1000000 || steps == 2000000 || steps % interval == 0) {
            unsigned long long writes = ram_w32 + ram_w8;
            printf("Progress steps=%llu pc=%08x VRAM writes=%llu IRQs=%u RAM stores=+%llu new_words=+%u last_pa=%08x last_pc=%08x SWIs=%u swaps=%u\n",
                   steps, current, vram_writes, irq_entries, writes - prev_writes,
                   ram_words - prev_words, ram_last, ram_pc, swi_entries, sd0.swaps);
            prev_writes = writes;
            prev_words = ram_words;
        }
    }
    if (!self) stop("instruction limit", PC);
    if (steps != 200 || PC != 36 || arm.arch_v4 != (sysreg[0] == 0x4401a102) ||
        main_ram[0] != 42 || video[0] != 42 || arm.reg[4] != 42 || arm.reg[5] != sysreg[0])
        fatal("Self-test failed: steps=%llu pc=%08x r4=%08x r5=%08x\n",
              steps, PC, arm.reg[4], arm.reg[5]);
    printf("PASS: 200 instructions, RAM -> VRAM = 42, CP15 ID = %08x\n",arm.reg[5]);
#ifdef ICEBIRD_HDMI
    if (vidc_frame_selftest()) fatal("VIDC20 self-test failed\n");
    puts("PASS: VIDC20 640x256, palette, 1/2/4 bpp and cursor clipping");
    if (vidc_vga_selftest()) fatal("VGA self-test failed\n");
    puts("PASS: VGA 640x480, 256 colours, scaled 800x600 and 1024x768, cursor, VRAM and VIDEND wrap");
    boot_selftest();
    rpc_clock_selftest();
    hdmi_selftest();
    if (rpc_ide_test()) fatal("IDE self-test failed\n");
    ide_trial_test=1;
    if (rpc_ide_test()) fatal("Temporary IDE self-test failed\n");
    ide_trial_test=0;
    if (arm.arch_v4) mmu_selftest(); // includes SA-110-only STM fast path
#endif
    free(image); free(main_ram); free(video);
    return 0;
}
