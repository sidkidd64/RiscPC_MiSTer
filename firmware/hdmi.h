// SPDX-License-Identifier: GPL-2.0-only
// RiscPC desktop transport. Included after the interpreter and display helpers.
// A vblank acknowledgement lets the CPU run without blocking on the monitor.
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <unistd.h>
#include "vidc_frame.h"
#define RPC_SCALE74 1

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error RiscPC needs a little-endian host
#endif

enum {
    IB_BASE = 0x34000000, IB_EVEN = 0x34040000, IB_ODD = 0x34080000,
    IB_ID = 0x52504346, IB_HEADER = 16, IB_MASK = 0xffffff,
    IB_MODE = 0x42000000, IB_WORDS = (640*256/2 + 256)/4,
    VGA_EVEN = 0x34100000, VGA_ODD = 0x34180000,
    VGA_MODE = 0x44000000, VGA_WORDS = (640*480 + 256*4)/4,
    SVGA_MODE = 0x53000000, SVGA_WORDS = (800*600 + 256*4)/4,
    RGB_EVEN = 0x34200000, RGB_ODD = 0x34400000,
    RGB_VGA_MODE = 0x54000000, RGB_VGA_WORDS = 640*480,
    RGB_SVGA_MODE = 0x55000000, RGB_SVGA_WORDS = 800*600,
    VIDC16_MODE = 0x56000000, VIDC16_CAP = 1u << 7,
    VIDC16_PIXELS = 320*480/2, // 32-bit words, two source pixels each
    VIDC16_WORDS = VIDC16_PIXELS + 640*2,
    SVGA_PROFILE_ID = 0x52504350, SVGA_CAP = 1u << 15, RGB_CAP = 1u << 14
};
_Static_assert(VIDC16_WORDS <= SVGA_WORDS && VIDC16_WORDS % 256 == 0,
               "raw VIDC20 payload and metadata fit the 512 KiB slots");
_Static_assert(SVGA_WORDS*4 <= VGA_ODD - VGA_EVEN, "SVGA must fit each DDR bank");
_Static_assert(VGA_ODD + SVGA_WORDS*4 <= RGB_EVEN && RGB_SVGA_WORDS*4 <= RGB_ODD - RGB_EVEN,
               "RGB and indexed banks must not overlap");
static inline void hdmi_fence(void);
#include "rpc_audio.h"
#include "rpc_stream.h"

// Only acknowledged 320x480/16 guest frames, after channel lookup and
// pointer composition. First frames establish a reference, never a delta.
struct hdmi_motion {
    unsigned first, changed, repeat;
    unsigned long long ms, peak_ms;
};
enum hdmi_delta { HDMI_OTHER, HDMI_FIRST, HDMI_REPEAT, HDMI_CHANGED };

// One sample per pair of acknowledged 320x480/16 tickets. VIDINIT changes
// between source captures are not necessarily completed animation frames.
struct hdmi_motion84 {
    uint64_t vidinit, between;
    unsigned multi, same_addr, ack_gt25, vb_extra, vb_unknown;
    unsigned long long ack_max_ms;
};

#ifdef RPC_MOTION86
// Classify a pair of accepted frames by two independent observations:
// the source addresses at capture and the colours at the output.
struct hdmi_motion86 {
    unsigned flip_change,flip_same,steady_change,steady_same,roundtrip;
    unsigned long long peak,start,end;
};
#endif

struct rpc_irq77 {
    unsigned sync, timer0, timer1, flyback, raised;
    unsigned long long max_gap;
};

struct hdmi_port {
    volatile uint32_t *status, *slot[2], *vga[2], *rgb[2];
    volatile uint32_t *pcm;
    uint32_t tick, sent, accepted;
    unsigned long long acknowledgements, heartbeat_ms, published_ms;
    unsigned width, height, bpp, transport, scaled, size[2], fresh;
    uint32_t seq, keys, mouse, releases, lost;
    unsigned long long bytes, check_ms;
    unsigned detached;
    unsigned pitch, votes;
    unsigned long long probe_ms, pitch_log_ms;
    uint32_t direct;
    unsigned first_page, visible_pages, direct_width, direct_bpp, direct_linear;
    unsigned svga, rgb_cap, vidc16, rgb_pixels, rgb_full;
    unsigned long long rgb_ticks, rgb_peak;
    unsigned indexed88,delta88,ack88,changed88,scans88,rows88;
    unsigned scale_full, scale_partial, scale_skip;
    unsigned long long scale_pixels, scale_ticks, scale_peak;
    struct hdmi_motion motion;
    enum hdmi_delta delta;
    unsigned long long motion_ack_ms, motion_since_ms;
    struct hdmi_motion84 motion84;
    uint32_t sent_init84, ack_init84, ack_tick84;
#ifdef RPC_MOTION86
    struct hdmi_motion86 motion86;
    uint32_t sent_addr86,ack_addr86;
    unsigned long long origin86;
#endif
    struct rpc_audio *audio;
    unsigned long long render_start;
    unsigned render_active, render_polls, scale_hz;
    unsigned irq77_enabled;
    struct rpc_irq77 irq77;
    uint32_t palette[256];
    struct vidc_lut lut;
    struct vidc_pair_lut pairs;
    struct cursor_view pointer;
    uint16_t top89[481]; // first output row of each indexed source line plus end
    uint8_t pending[RGB_SVGA_WORDS / 256]; // bank bits per KiB, or source line in indexed mode
};
static volatile sig_atomic_t hdmi_stop;
static void hdmi_interrupt(int sig) { (void)sig; hdmi_stop = 1; }

static unsigned long long hdmi_ms(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) fatal("No monotonic clock\n");
    return (unsigned long long)t.tv_sec*1000 + t.tv_nsec/1000000;
}

static int hdmi_core(void)
{
    int fd = open("/tmp/CORENAME",O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    char name[64] = {0};
    ssize_t n = read(fd,name,sizeof name - 1);
    close(fd);
    name[strcspn(name,"\r\n")] = 0;
    return n > 0 && !strcasecmp(name,"RiscPC");
}

static int hdmi_check_ram(FILE *f)
{
    unsigned long long low, high;
    int seen = 0;
    char line[256];
    while (fgets(line,sizeof line,f)) {
        if (!strstr(line,"System RAM")) continue;
        if (sscanf(line," %llx-%llx",&low,&high) != 2 || low >= high) return 0;
        if (low < RGB_ODD + ((RGB_SVGA_WORDS*4 + 4095) & ~4095u) && high >= IB_BASE) return 0;
        if (high < IB_BASE) seen = 1;
    }
    return seen && !ferror(f);
}

static volatile uint32_t *hdmi_map(int fd, unsigned base, size_t bytes)
{
    void *p = mmap(NULL,bytes,PROT_READ|PROT_WRITE,MAP_SHARED,fd,base);
    if (p == MAP_FAILED) { perror("RiscPC DDR mmap"); exit(1); }
    return p;
}

static int hdmi_request_svga(void)
{
    const char *request = getenv("RISCPC_SVGA73");
    return request && !strcmp(request,"1");
}

// A previous RBF can leave a valid-looking profile behind in DDR.
// Require an advancing profile heartbeat matching the RPC46 beacon.
static unsigned hdmi_caps(const volatile uint32_t *status, unsigned old_tick)
{
    uint32_t profile = status[2];
    unsigned tick = profile >> 24;
    const char *mode82=getenv("RISCPC_TEST82");
    uint32_t id=status[3];
    int supported=mode82 && !strcmp(mode82,"1") ?
                  (id==0x52504352u || id==0x52504348u || id==0x52504357u || id==0x52504344u || id==0x5250434du) : id==SVGA_PROFILE_ID;
    if (!supported || status[1] != IB_ID ||
        tick == old_tick || tick != (status[0] >> 24)) return 0;
    unsigned caps = profile & (SVGA_CAP | RGB_CAP);
    if (caps == (SVGA_CAP | RGB_CAP)) caps |= id==0x5250434du ? VIDC16_CAP : profile & VIDC16_CAP;
    return caps;
}

static int hdmi_vidc16_enabled(unsigned caps)
{
    const char *legacy=getenv("RISCPC_RGB332");
    return (caps & VIDC16_CAP) && (!legacy || strcmp(legacy,"1"));
}

static int hdmi_open(struct hdmi_port *p)
{
    if (!hdmi_core()) fatal("Load Computer -> RiscPC v0.0.50 first (check /tmp/CORENAME)\n");
    FILE *f = fopen("/proc/iomem","r");
    if (!f || !hdmi_check_ram(f)) fatal("Cannot verify the MiSTer DDR window. No writes.\n");
    fclose(f);
    int lock = open("/tmp/icebird-live.lock",O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    if (lock < 0 || flock(lock,LOCK_EX|LOCK_NB))
        fatal("Sender lock unavailable. Stop riscpc-live or an earlier desktop first.\n");
    int fd = open("/dev/mem",O_RDWR|O_CLOEXEC|O_SYNC);
    if (fd < 0) { perror("MiSTer /dev/mem"); exit(1); }
    p->status = hdmi_map(fd,IB_BASE,4096);
    p->pcm = hdmi_map(fd,PCM_BASE,4*PCM_FRAMES);
    p->slot[0] = hdmi_map(fd,IB_EVEN,IB_WORDS*4);
    p->slot[1] = hdmi_map(fd,IB_ODD,IB_WORDS*4);
    p->vga[0] = hdmi_map(fd,VGA_EVEN,SVGA_WORDS*4);
    p->vga[1] = hdmi_map(fd,VGA_ODD,SVGA_WORDS*4);
    unsigned profile_tick = p->status[2] >> 24;
    unsigned long long deadline = hdmi_ms()+2000;
    unsigned changes = 0, tick = p->status[0] >> 24;
    while (changes < 2 && !hdmi_stop) {
        usleep(1000);
        unsigned next = p->status[0] >> 24;
        if (p->status[1] != IB_ID) changes = 0;
        else if (tick != next) ++changes;
        tick = next;
        if (hdmi_ms() >= deadline) fatal("No RPC46 heartbeat. Check RiscPC.rbf version.\n");
    }
    if (!hdmi_stop && !hdmi_core()) fatal("Core changed during startup. No writes.\n");
    if (!hdmi_stop) {
        // The FPGA writes the two beacons separately at each vblank.
        // Retry a torn read without ever trusting a stale profile.
        unsigned caps = 0;
        for (unsigned i=0; i<40 && !caps; ++i) {
            hdmi_fence();
            caps = hdmi_caps(p->status,profile_tick);
            if (!caps) usleep(1000);
        }
        p->svga = !!(caps & SVGA_CAP);
        p->rgb_cap = !!(caps & RGB_CAP);
        p->vidc16 = hdmi_vidc16_enabled(caps);
        if (hdmi_request_svga() && (!p->svga || !p->rgb_cap))
            fatal("No SVGA/RGB support. Return to the MiSTer main menu and run RiscPC_RMA73. No writes.\n");
        if (p->rgb_cap) {
            p->rgb[0] = hdmi_map(fd,RGB_EVEN,RGB_SVGA_WORDS*4);
            p->rgb[1] = hdmi_map(fd,RGB_ODD,RGB_SVGA_WORDS*4);
        }
        printf("HDMI profile SVGA=%u RGB=%u VIDC16=%u\n",p->svga,p->rgb_cap,p->vidc16);
    }
    close(fd);
    if (!hdmi_stop) puts("RPC46 heartbeat OK. Source -> Auto. Stop with Win+F12 -> Stop desktop or Ctrl+C after guest shutdown.");
    return lock;
}

static inline void hdmi_fence(void)
{
#ifdef __arm__
    __asm__ volatile ("dsb sy" ::: "memory");
#else
    __sync_synchronize();
#endif
}

// A newly selected core may leave the old signature in RAM. Recheck
// ownership independently of vblank before PCM and frame publication.
// A lost link disables the final mute write too. Normal shutdown still
// sends mute and always closes the IDE volumes via the caller.
static void hdmi_detach(struct hdmi_port *p, const char *why)
{
    fprintf(stderr,"%s. Stopping DDR output.\n",why);
    hdmi_stop = 1;
    p->detached = 1;
}

static int hdmi_online(struct hdmi_port *p, unsigned long long now)
{
    if (p->status[1] != IB_ID) hdmi_detach(p,"RPC46 signature lost");
    else if (now - p->heartbeat_ms > 50 && p->tick == (p->status[0] >> 24))
        hdmi_detach(p,"FPGA heartbeat stopped");
    else if (now >= p->check_ms) {
        p->check_ms = now + 8;
        if (!hdmi_core()) hdmi_detach(p,"Core changed");
    }
    return !hdmi_stop;
}

// The FPGA commits one 64-bit {sequence, event} before publishing its head.
// Sequence differences are modulo 2^32. The guest never sees stale events
// from boot, a previous sender, an overwritten slot or the OSD.
enum { RPC_HEAD = 32, RPC_RING = 256, RPC_MASK = 127, RPC_ID = 0x52504349 };

static void rpc_drain(struct hdmi_port *p)
{
    volatile uint32_t *s = p->status;
    if (s[RPC_HEAD+1] != RPC_ID) {
        hdmi_detach(p,"Input channel offline");
        return;
    }
    uint32_t head = s[RPC_HEAD];
    if (head == p->seq) return;
    if (head - p->seq > RPC_MASK+1u) goto lost;
    hdmi_fence();
    while (head != p->seq) {
        uint32_t next = p->seq + 1;
        volatile uint32_t *slot = s + RPC_RING + 2*(next & RPC_MASK);
        if (slot[1] != next) goto lost;
        hdmi_fence();
        uint32_t event = slot[0];
        hdmi_fence();
        if (slot[1] != next) goto lost;
        // Supervisor control stays active during boot. Never inject it
        // into the guest, including while input is masked by the OSD.
        if (event == 0x04000000u) {
            p->seq = next;
            hdmi_stop = 1;
            puts("OSD Stop desktop received.");
            return;
        }
        if (!rpc_realtime) { p->seq = next; continue; }
        rpc_input_event(event);
        if ((event >> 24) == 1) ++p->keys;
        if ((event >> 24) == 2) ++p->mouse;
        if ((event >> 24) == 3) ++p->releases;
        p->seq = next;
    }
    return;
lost:
    rpc_release_all();
    ++p->lost;
    p->seq = s[RPC_HEAD];
}

// Spans include the old pointer, to erase it, and the new pointer.
static void hdmi_pointer_pages(uint8_t *changed, struct cursor_view c, unsigned width, int height)
{
    if (!c.shape || c.y >= height || c.y + c.height <= 0) return;
    unsigned top = c.y < 0 ? 0 : (unsigned)c.y;
    unsigned bottom = c.y + c.height < height ? c.y + c.height : height;
    unsigned first = (top * width) >> 10;
    memset(changed + first,1,((bottom * width + 1023) >> 10) - first);
}

static int hdmi_svga(const struct hdmi_port *p)
{
    return p->svga &&
        (display.raw[0x84] & 0x3ffe) - (display.raw[0x83] & 0x3ffe) == 800 &&
        (display.raw[0x94] & 0x1fff) - (display.raw[0x93] & 0x1fff) == 600;
}

// Only linear, aligned 8bpp VRAM has a direct 1:1 mapping.
// Dirty state on each slot survives until that specific slot is writable.
// DMA wrap, low-bpp conversion, scaling, blanking and base-address
// changes always take the full frame path.
static int hdmi_vga(struct hdmi_port *p, uint32_t *out, struct cursor_view c)
{
    int svga = hdmi_svga(p);
    unsigned width = svga ? 800 : 640, height = svga ? 600 : 480;
    unsigned pixels = width*height, pages = (pixels + 1023) >> 10;
    uint32_t addr = video_addr[3] & 0x1fffffffu, end = vidc_end(addr);
    unsigned offset = (addr - VRAM) & (2*MIB-1);
    if (vidc_depth(display.raw[0xe0]) != 8 || !(video_ctrl & 0x20) ||
        display.bounds != 15 ||
        (display.raw[0x84] & 0x3ffe) - (display.raw[0x83] & 0x3ffe) != width ||
        (display.raw[0x94] & 0x1fff) - (display.raw[0x93] & 0x1fff) != height ||
        (offset & 1023) || offset + pixels > 2*MIB ||
        addr < VRAM || end > VRAM + 16*MIB || addr + pixels > end) {
        p->direct = 0;
        return p->svga ? vidc_indexed(out,svga) : vidc_vga(out);
    }
    uint8_t *changed = vram_dirty + (offset >> 10);
    if (p->direct != addr || p->direct_width != width || p->direct_bpp != 8 ||
        !memchr(changed,0,pages)) {
        p->direct = addr;
        p->direct_width = width;
        p->direct_bpp = 8;
        memset(p->pending,3,sizeof p->pending);
        memcpy(out,(uint8_t*)video + offset,pixels);
    } else {
        hdmi_pointer_pages(changed,p->pointer,width,height);
        hdmi_pointer_pages(changed,c,width,height);
        for (unsigned i = 0; i < pages; ++i) {
            if (!changed[i]) continue;
            unsigned n = pixels - i*1024;
            memcpy(out + i * 256,(uint8_t*)video + offset + i * 1024,n < 1024 ? n : 1024);
            p->pending[i] = 3;
        }
    }
    memset(changed,0,pages);
    p->pointer = c;
    // At 800x600, the palette begins inside the last pixel page and
    // continues into the next page. Both banks need both parts.
    p->pending[pixels >> 10] = 3;
    p->pending[pages] = 3;
    vidc_composite(out,c,width,height);
    return 8;
}

// The guest cannot run its mixer while the HPS is converting a frame.
// Count the whole pause when testing a held bank for stability, even if
// individual PCM services were close together. Leave any DMA interrupt
// pending for the normal instruction boundary. Never advance guest time
// by an estimated frame cost.
static void hdmi_audio_at(struct hdmi_port *p, unsigned long long tick)
{
    struct rpc_audio *a = p->audio;
    // A sub-2ms poll can cross the settle deadline before we know
    // how long the entire render will take. Only honour stability
    // already established on entry. Keep the 40ms limit in audio_ready.
    if (a->hold && tick>p->render_start &&
        (tick-p->render_start >= 4000 || a->stable >= p->render_start ||
         p->render_start-a->stable < rpc_audio_settle(a)))
        a->stable = tick;
    if (tick-a->tick < 250) return;
    rpc_audio_service(a,tick);
    ++p->render_polls;
}

static void hdmi_audio_check(struct hdmi_port *p)
{
    if (p->render_active && !hdmi_stop) hdmi_audio_at(p,rpc_now());
}

static void hdmi_audio_begin(struct hdmi_port *p)
{
    if (!p->render_active && p->audio && rpc_realtime && !hdmi_stop &&
        sd0.initialized && (sd0.control & 0x20) && sd0.hz == 41666) {
        p->render_active = 1;
        p->render_start = rpc_now();
        hdmi_audio_at(p,p->render_start);
    }
}

static int rpc_irq77_enabled(void)
{
    const char *base=getenv("RISCPC_BASE77"), *opt=getenv("RISCPC_IRQ77");
    return rpc_profile->cpu==CPUModel_SA110 && !rpc_batch.reference &&
           !rpc_batch.old_burst && !rpc_batch.no_native &&
           (!base || strcmp(base,"1")) && (!opt || strcmp(opt,"0"));
}

// No guest instructions run during presentation. Settle the two timers
// and the field clock to the final Scale74 sample before handing control
// back to arm_exec. PCM has its own clock and has already been serviced.
// The next regular rpc_sync pays only the time since this sample.
static void rpc_irq77_settle(struct hdmi_port *p,unsigned long long tick)
{
    if (!p->irq77_enabled || !rpc_realtime || hdmi_stop || p->detached ||
        tick<=rpc_last_tick) return;
    unsigned long long gap=tick-rpc_last_tick;
    unsigned t0=clocks[0].expiries, t1=clocks[1].expiries, fb=frame_edges;
    unsigned event=arm.event;
    rpc_sync(tick);

    // Count elapsed edges even if masked or coalesced. "raised" counts
    // low-to-high transitions on the IRQ input, not guest IRQ entries.
    struct rpc_irq77 *s=&p->irq77;
    ++s->sync;
    s->timer0+=clocks[0].expiries-t0;
    s->timer1+=clocks[1].expiries-t1;
    s->flyback+=frame_edges-fb;
    s->raised+=arm.event & ~event & 1u;
    if (gap>s->max_gap) s->max_gap=gap;
}

static void rpc_irq77_report(struct hdmi_port *p)
{
    struct rpc_irq77 *s=&p->irq77;
    if (!s->sync) return;
    printf("IRQ77 sync=%u timer0=%u timer1=%u flyback=%u raised=%u max_gap_us=%llu\n",
           s->sync,s->timer0,s->timer1,s->flyback,s->raised,s->max_gap/2);
    *s=(struct rpc_irq77){0};
}

// Command 0x56. Send the original 320x480 pixels in the same space as
// the old horizontally doubled 8-bit plane. Metadata has a separate
// 1 KiB colour table, then 256 bytes of registers and 480 cursor rows.
// Clip the vertical extent here. The FPGA clips the horizontal span.
static void hdmi_vidc16_meta(struct hdmi_port *p,uint32_t *frame,struct cursor_view c,
                             int refresh)
{
    uint32_t *table=frame+VIDC16_PIXELS;
    if (refresh || memcmp(p->palette,display.palette,sizeof p->palette)) {
        memcpy(p->palette,display.palette,sizeof p->palette);
        for (unsigned i=0;i<256;i++) table[i]=display.palette[i]&0xffffff;
        p->pending[VIDC16_PIXELS/256]=3;
    }
    if (refresh || c.shape || p->pointer.shape) {
        uint32_t *ptr=table+256;
        memset(ptr,0,4096);
        ptr[0]=320;
        int top=c.y<0 ? 0 : c.y, bottom=c.y+c.height;
        if (bottom>480) bottom=480;
        if (c.shape && c.x>=-31 && c.x<320 && top<bottom) {
            ptr[0]=(uint32_t)c.x;
            for (unsigned i=1;i<=3;i++) ptr[i]=vidc_rgb(display.raw[0x40+i*16]);
            memcpy(ptr+64+2*top,c.shape+8*(top-c.y),8*(bottom-top));
        }
        memset(p->pending+VIDC16_PIXELS/256+1,3,4);
    }
    p->pointer=c;
}

// A 16bpp span expands into two DDR pages for native RGB or one page
// for doubled RGB332. Only aligned VRAM can use the guest dirty bitmap.
static int hdmi_rgb(struct hdmi_port *p, uint32_t *out, struct cursor_view c,
                    unsigned *converted)
{
    unsigned bpp = vidc_depth(display.raw[0xe0]);
    unsigned width = (display.raw[0x84] & 0x3ffe) - (display.raw[0x83] & 0x3ffe);
    unsigned height = (display.raw[0x94] & 0x1fff) - (display.raw[0x93] & 0x1fff);
    int pair = bpp == 16 && width == 320 && height == 480;
    if ((bpp != 16 && bpp != 32) || !(video_ctrl & 0x20) || display.bounds != 15 ||
        (!pair && !(p->rgb_cap && ((width == 640 && height == 480) || hdmi_svga(p)))))
        return 0;

    uint32_t addr = video_addr[3] & 0x1fffffffu, start = video_addr[2], end = vidc_end(addr);
    unsigned bytes = width*height*(bpp/8), pages = (bytes + 1023) >> 10;
    int dram = vidc_dram(addr);
    if (dram ? !vidc_dram_valid(bytes,addr,start,end)
             : !vidc_dma_valid(bytes,addr,start,end)) return 0;

    int raw=pair && p->vidc16;
    if (pair) hdmi_audio_begin(p);
    unsigned offset = (addr - VRAM) & (2*MIB-1);
    unsigned linear = !dram && !(offset & 1023) && offset + bytes <= 2*MIB &&
                      addr + bytes <= end;
    int refresh = p->direct != addr || p->direct_width != width ||
                  p->direct_bpp != bpp || p->direct_linear != linear ||
                  (raw ? p->transport!=VIDC16_MODE :
                   p->transport==VIDC16_MODE || memcmp(p->palette,display.palette,sizeof p->palette));
    int replace_raw=refresh;
#ifdef RPC_MOTION86
    // On a VIDC16 flip the old output is still a valid reference. Read
    // EVERY source page (refresh remains true), but only copy and mark
    // pages that actually changed. Keep any outstanding catch-up bits
    // for the other DDR bank. A blank or a mode change breaks continuity.
    if (raw && p->transport==VIDC16_MODE && p->delta!=HDMI_OTHER &&
        p->direct && p->direct_width==320 && p->direct_bpp==16)
        replace_raw=0;
#endif
    if (refresh) {
        p->direct = addr;
        p->direct_width = width;
        p->direct_bpp = bpp;
        p->direct_linear = linear;
        if (!raw) memcpy(p->palette,display.palette,sizeof p->palette);
        if (pair && !raw) {
            vidc_pair_init(&p->pairs,out + bytes/4);
            p->pending[pages] = 3; // indexed palette occupies a separate page
        } else if (!pair) vidc_lut_init(&p->lut);
    }
    if (raw) hdmi_vidc16_meta(p,out,c,replace_raw);
    static uint8_t prior[RGB_SVGA_WORDS*4];
    uint8_t split[1024], local[RGB_SVGA_WORDS/256];
    uint8_t *dirty = vram_dirty + (offset >> 10);
    uint8_t *changed = linear && !pair ? dirty : local;
    if (changed == local) memset(changed,0,pages);
    unsigned stride = width*(bpp/8);
    if (!raw) {
        hdmi_pointer_pages(changed,p->pointer,stride,height);
        hdmi_pointer_pages(changed,c,stride,height);
    }
    unsigned expand = pair ? 1 : 32/bpp;
    for (unsigned i=0; i<pages; ++i) {
        if (pair && !(i & 31) && i) hdmi_audio_check(p);
        unsigned pos = i*1024, n = bytes-pos;
        if (n > 1024) n = 1024;
        const uint8_t *src;
        if (linear) {
            if (!refresh && !dirty[i] && !changed[i]) continue;
            src = (const uint8_t *)video + offset + pos;
        } else {
            src = vidc_row(addr+pos,start,end,n,split);
        }
        if (raw) {
            // The outgoing image is itself the raw DMA snapshot. Avoid
            // another frame copy and never draw the cursor into this plane.
            uint32_t *dst=out+i*256;
            if (!replace_raw && !memcmp(dst,src,n)) continue;
            memcpy(dst,src,n);
            *converted+=n/2;
            p->pending[i]=3;
            continue;
        }
        // A 16bpp effect can repeatedly clear already black areas. The
        // pointer spans must be restored even when the source is unchanged.
        if (!linear || pair) {
            if (!refresh && !changed[i] && !memcmp(prior+pos,src,n)) continue;
            memcpy(prior+pos,src,n);
        }
        unsigned words = n*expand/4;
        if (pair) vidc_pairs(out + i*256,src,words,&p->pairs);
        else vidc_truecolour(out + i*256*expand,src,words,bpp,&p->lut);
        *converted += pair ? words*2 : words;
        p->pending[i*expand] = 3;
        if (words > 256) p->pending[i*expand+1] = 3;
    }
    if (linear) memset(dirty,0,pages);
    p->pointer = c;
    if (!raw) vidc_pointer(out,c,width,height,pair ? out + bytes/4 : NULL,pair ? 2 : 1);
    return bpp;
}

// The FPGA commits the ticket and its 8-bit vblank counter together.
// Compare the acknowledged captures, not the current guest VIDINIT:
// the guest may already be drawing or switching the next page.
static void hdmi_motion_ack84(struct hdmi_port *p,unsigned tick,unsigned long long now)
{
    if (p->delta!=HDMI_FIRST) {
        struct hdmi_motion84 *m=&p->motion84;
        uint32_t n=p->sent_init84-p->ack_init84;
#ifdef RPC_MOTION86
        if (n && p->sent_addr86==p->ack_addr86) ++p->motion86.roundtrip;
#endif
        m->vidinit+=n;
        if (n>1) {
            ++m->multi;
            m->between+=n-1;
        }
        if (!n && p->delta==HDMI_CHANGED) ++m->same_addr;
        unsigned long long ms=now-p->motion_ack_ms;
        if (ms>m->ack_max_ms) m->ack_max_ms=ms;
        if (ms>25) ++m->ack_gt25;
        // A full tick wrap takes over four seconds at 60 Hz. Do not
        // estimate field counts after prolonged polling interruptions.
        unsigned fields=(tick-p->ack_tick84)&255;
        if (!fields || ms>=3000) ++m->vb_unknown;
        else m->vb_extra+=fields-1;
    }
    p->ack_init84=p->sent_init84;
    p->ack_tick84=tick;
}

// Keep the pending classification and both timestamps across report
// boundaries. A long pause remains visible even if it spans two intervals.
static void hdmi_motion_ack(struct hdmi_port *p, unsigned long long now)
{
    struct hdmi_motion *s = &p->motion;
    if (p->delta == HDMI_FIRST) {
        ++s->first;
        p->motion_since_ms = now;
    } else {
        unsigned long long held = now - p->motion_since_ms;
#ifdef RPC_MOTION86
        struct hdmi_motion86 *m=&p->motion86;
        if (p->sent_addr86!=p->ack_addr86) {
            if (p->delta==HDMI_CHANGED) ++m->flip_change;
            else ++m->flip_same;
        } else {
            if (p->delta==HDMI_CHANGED) ++m->steady_change;
            else ++m->steady_same;
        }
        // The previous image may predate the first audible submission.
        // Keep the hold across reports but never include the silent lead.
        unsigned long long start=p->motion_since_ms;
        if (start<p->origin86) start=p->origin86;
        if (now-start>m->peak) {
            m->peak=now-start;
            m->start=start-p->origin86;
            m->end=now-p->origin86;
        }
#endif
        if (held > s->peak_ms) s->peak_ms = held;
        s->ms += now - p->motion_ack_ms;
        if (p->delta == HDMI_CHANGED) {
            ++s->changed;
            p->motion_since_ms = now;
        } else ++s->repeat;
    }
#ifdef RPC_MOTION86
    p->ack_addr86=p->sent_addr86;
#endif
    p->motion_ack_ms = now;
}

// Compare final colour, not raw code. Palette aliases, transparent
// cursor pens, clipped rows and changes under an opaque cursor all matter.
// Both images here are cached HPS memory. Neither points into uncached DDR.
static inline uint32_t hdmi_vidc16_colour(const uint32_t *table,unsigned val,
                                         unsigned x,unsigned y)
{
    const uint32_t *ptr=table+256;
    unsigned dx=x-ptr[0]; // unsigned subtraction also clips negative origins
    if (dx<32) {
        unsigned pen=(ptr[64+y*2+(dx>>4)]>>((dx&15)*2))&3;
        if (pen) return ptr[pen];
    }
    return ((table[val&255]&255)<<16) | (table[(val>>4)&255]&0xff00) |
           (table[val>>8]>>16);
}

static int hdmi_vidc16_diff(struct hdmi_port *p,const uint32_t *a,const uint32_t *b)
{
    const uint32_t *ta=a+VIDC16_PIXELS,*tb=b+VIDC16_PIXELS;
    int palette=memcmp(ta,tb,1024)!=0;
    int cursor=memcmp(ta+256,tb+256,4096)!=0;
    if (!palette && !cursor && !memchr(p->pending,3,VIDC16_PIXELS/256)) return 0;
    for (unsigned y=0;y<480;y++) {
        if (!(y&15)) hdmi_audio_check(p);
        unsigned i=y*160;
        // A bit remaining only in the destination bank is a catch-up
        // write. Skip unchanged scanlines unless the palette or a cursor
        // touching this line could affect their colour.
        int pens=cursor && (ta[320+2*y] || ta[321+2*y] || tb[320+2*y] || tb[321+2*y]);
        if (!palette && !pens && p->pending[i>>8]!=3 && p->pending[(i+159)>>8]!=3) continue;
        for (unsigned x=0;x<320;x+=2,i++) {
            uint32_t u=a[i],v=b[i];
            if (!palette && !pens && u==v) continue;
            if (hdmi_vidc16_colour(ta,u&65535,x,y)!=hdmi_vidc16_colour(tb,v&65535,x,y) ||
                hdmi_vidc16_colour(ta,u>>16,x+1,y)!=hdmi_vidc16_colour(tb,v>>16,x+1,y))
                return 1;
        }
    }
    return 0;
}

#include "rpc_publish89.h"

// Each DDR slot has a different history. Always publish the ticket, but
// write only changed 256-byte blocks. No reads from uncached pixel memory.
static void hdmi_copy(struct hdmi_port *p, unsigned bank, const uint32_t *src, unsigned words)
{
    enum { BLOCK = 64 };
    _Static_assert(IB_WORDS % BLOCK == 0 && VGA_WORDS % BLOCK == 0 &&
                   SVGA_WORDS % BLOCK == 0 && RGB_VGA_WORDS % 256 == 0 &&
                   RGB_SVGA_WORDS % 256 == 0, "Whole DDR blocks required");
    static uint32_t shadow[2][RGB_SVGA_WORDS];
    uint32_t *old = shadow[bank];
    if (p->indexed88 && words==VGA_WORDS) {
        hdmi_publish89(p,bank,src,old);
        return;
    }
    // The opposite slot holds the last ACK. The RGB332 output palette is
    // fixed and injective, so comparing the indexed pixel plane is exact.
    // The general raster fallback does not maintain per-page dirty bits.
    const uint32_t *prev = shadow[bank ^ 1];
    if (words==VIDC16_WORDS && p->delta==HDMI_REPEAT && hdmi_vidc16_diff(p,prev,src))
        p->delta=HDMI_CHANGED;
    if (!p->direct && p->delta == HDMI_REPEAT && memcmp(prev,src,640*480))
        p->delta = HDMI_CHANGED;
    volatile uint32_t *out = words == IB_WORDS ? p->slot[bank] :
                             words > SVGA_WORDS ? p->rgb[bank] : p->vga[bank];
    for (unsigned i = 0; i < words; i += BLOCK) {
        if (!(i & 8191) && p->render_active) hdmi_audio_check(p);
        if (p->direct && !(i & 255)) {
            uint8_t *dirty = &p->pending[i >> 8];
            if (!(*dirty & (1u << bank))) {
                i += 256 - BLOCK;
                continue;
            }
            // A catch-up copy has only the destination bit. Both bits
            // identify a freshly converted page, even when it happens to
            // match the destination (A/B/A). Stop after one difference.
            if (words!=VIDC16_WORDS && p->delta == HDMI_REPEAT && *dirty == 3 && i < 640*480/4 &&
                memcmp(prev+i,src+i,1024))
                p->delta = HDMI_CHANGED;
            *dirty &= ~(1u << bank);
        }
        if (p->size[bank] == words && !memcmp(old+i,src+i,BLOCK*4)) continue;
        memcpy(old+i,src+i,BLOCK*4);
        for (unsigned j = i; j < i+BLOCK; ++j) out[j] = src[j];
        p->bytes += BLOCK*4;
    }
    p->size[bank] = words;
}

// In VGA mode the FPGA scans the acknowledged parity directly from DDR.
// Never touch that slot, including at the 24-bit counter wrap or restart.
static uint32_t hdmi_ticket(uint32_t header, uint32_t status)
{
    uint32_t t = header & IB_MASK, ack = status & IB_MASK;
    do { t = t == IB_MASK ? 1 : t + 1; }
    while (ack && !((ack ^ t) & 1));
    return t;
}

static void hdmi_selftest(void)
{
    rpc_audio_selftest();
    if (rpc_input_selftest()) fatal("Key or mouse decoder failed\n");
    static uint32_t s[1024], buffers[2][IB_WORDS], frame[IB_WORDS];
    struct hdmi_port p = { .status = s, .slot = {buffers[0],buffers[1]} };
    s[RPC_HEAD+1] = RPC_ID;
    s[RPC_HEAD] = p.seq = 0xfffffffeu;
    rpc_realtime = 1;
    bank_b.mask = IOMD_IRQB_KEYBOARD_RX;
    keyboard.status = K_ENABLE | K_EMPTY;
    s[RPC_RING+254] = 0x0100021c;
    s[RPC_RING+255] = 0xffffffffu;
    s[RPC_RING] = 0x02010309;
    s[RPC_RING+1] = 0;
    s[RPC_HEAD] = 0;
    rpc_drain(&p);
    keyboard_tick();
    if (p.keys != 1 || p.mouse != 1 || !(arm.event & 1) ||
        keyboard_io(4,0,0) != 0x1c || (arm.event & 1) ||
        board_input() != 0x30 || position[0] != 3 || position[1] != 1)
        fatal("Input link or keyboard IRQ failed\n");
    s[RPC_RING+2] = 0x03000000;
    s[RPC_RING+3] = s[RPC_HEAD] = 1;
    rpc_drain(&p);
    keyboard_tick();
    keyboard_tick(); // Full receiver must keep its unread prefix.
    if (keyboard_io(4,0,0) != 0xf0 || board_input() != 0x70)
        fatal("OSD release failed\n");
    keyboard_tick();
    if (keyboard_io(4,0,0) != 0x1c) fatal("Missing break code\n");
    s[RPC_HEAD] = 130;
    rpc_drain(&p);
    s[RPC_HEAD] = 131; // invalid tag
    rpc_drain(&p);
    if (p.lost != 2 || p.seq != 131) fatal("Input overrun failed\n");
    rpc_realtime = 0;
    for (int ready=0; ready<=1; ++ready) {
        rpc_realtime = ready;
        uint32_t seq = p.seq + 1;
        s[RPC_RING+2*(seq & RPC_MASK)] = 0x04000000;
        s[RPC_RING+2*(seq & RPC_MASK)+1] = s[RPC_HEAD] = seq;
        rpc_drain(&p);
        if (!hdmi_stop || p.seq != seq || p.keys != 1 || p.mouse != 1)
            fatal("OSD stop failed\n");
        hdmi_stop = 0;
    }
    rpc_realtime = 0;
    puts("PASS: OSD stop during boot and at the desktop");
    puts("PASS: USB keys, PS/2 IRQ, three mouse buttons, OSD release, ring wrap and overrun");
    hdmi_copy(&p,0,frame,IB_WORDS);
    hdmi_copy(&p,1,frame,IB_WORDS);
    hdmi_copy(&p,0,frame,IB_WORDS);
    frame[IB_WORDS-1] = 0x123456;
    hdmi_copy(&p,0,frame,IB_WORDS);
    if (p.bytes != 8*IB_WORDS + 256 || buffers[1][IB_WORDS-1] ||
        memcmp(frame,buffers[0],sizeof frame)) fatal("DDR shadow failed\n");
    if (hdmi_ticket(IB_MASK, IB_MASK) != 2 || hdmi_ticket(34, 33) != 36 ||
        hdmi_ticket(13,13) != 14 || hdmi_ticket(IB_MASK,0) != 1)
        fatal("VGA ticket parity failed\n");
    puts("PASS: both DDR banks, unchanged frame, partial update and VGA ticket wrap");
}

// Feed the FPGA's existing 640x256 four-bit plane directly. One byte
// holds the two identical horizontal pixels. The FPGA stretches the
// 256 rows to 480, avoiding a 307200-byte host expansion per refresh.
static unsigned vidc_packed320(uint32_t out[20544], struct cursor_view pointer)
{
    unsigned bpp=vidc_depth(display.raw[0xe0]);
    if ((bpp!=2 && bpp!=4) || !(video_ctrl&0x20) || display.bounds!=15 ||
        (display.raw[0x84]&0x3ffe)-(display.raw[0x83]&0x3ffe)!=320 ||
        (display.raw[0x94]&0x1fff)-(display.raw[0x93]&0x1fff)!=256) return 0;
    unsigned stride=40*bpp;
    uint32_t init=video_addr[3]&0x1fffffffu, start=video_addr[2], end=vidc_end(init);
    if (vidc_dram(init) ? !vidc_dram_valid(stride*256,init,start,end) :
                          !vidc_dma_valid(stride*256,init,start,end)) return 0;

    static uint32_t two[256];
    static uint16_t four[256];
    if (!four[255]) {
        for (unsigned v=0;v<256;++v) {
            four[v]=17*((v&15) | ((v>>4)<<8));
            for (unsigned i=0;i<4;i++) two[v]|=(17*((v>>(2*i))&3))<<(8*i);
        }
    }
    uint8_t scratch[160];
    for (unsigned y=0;y<256;++y) {
        const uint8_t *s=vidc_row(init+y*stride,start,end,stride,scratch);
        uint32_t *d=out+y*80;
        if (bpp==2) {
            for (unsigned i=0;i<80;i++) d[i]=two[s[i]];
        } else {
            for (unsigned i=0;i<80;i++) d[i]=four[s[2*i]] | ((uint32_t)four[s[2*i+1]]<<16);
        }
    }
    uint32_t *palette=out+20480;
    memset(palette,0,256);
    for (unsigned i=0;i<(1u<<bpp);i++) palette[i]=vidc_rgb(display.palette[i]);
    if (pointer.shape) {
        // The hardware cursor is independent of the image plane. Use
        // spare pens at 2bpp and the closest active colour at 4bpp.
        unsigned map[4]={0,13,14,15};
        for (unsigned i=1;i<=3;i++) {
            uint32_t colour=vidc_rgb(display.raw[0x40+i*16]);
            if (bpp==2) palette[map[i]]=colour;
            else map[i]=vidc_nearest(palette,16,colour);
        }
        for (int y=0;y<256;y++) {
            int line=y-pointer.y;
            if (line<0 || line>=pointer.height) continue;
            const uint8_t *row=pointer.shape+8*line;
            for (unsigned x=0;x<32;x++) {
                unsigned dx=pointer.x+x;
                unsigned pen=(row[x/4]>>(2*(x&3)))&3;
                if (pen && dx<320) ((uint8_t *)out)[y*320+dx]=17*map[pen];
            }
        }
    }
    return bpp;
}

// Some overscan programs draw a 768-byte raster while a VGA monitor
// profile leaves the OS in mode 28. Only the opt-in launcher may infer
// a different layout. Never alter guest registers, palette or memory.
static unsigned hdmi_pitch(struct hdmi_port *p,unsigned long long now)
{
    unsigned width=(display.raw[0x84]&0x3ffe)-(display.raw[0x83]&0x3ffe);
    unsigned height=(display.raw[0x94]&0x1fff)-(display.raw[0x93]&0x1fff);
    unsigned init=video_addr[3]&0x1fffffffu, start=video_addr[2], end=vidc_end(init);
    unsigned pitch=width==640 ? 768 : 384, bytes=pitch*288;
    int valid=rpc_realtime && display.bounds==15 && (video_ctrl&0x20) &&
              vidc_depth(display.raw[0xe0])==8 &&
              ((width==640 && height==480) || (width==320 && height==240)) &&
              vidc_dma_valid(bytes,init,start,end);
    if (!valid || (p->pitch && pitch!=p->pitch)) {
        p->pitch=p->votes=0;
        p->probe_ms=0;
    }
    if (now<p->probe_ms) return p->pitch;
    p->probe_ms=now+250;
    unsigned match=0, normal=0, duplicate=0, repeat=0, detail=0;
    unsigned distinct=0, pairs=0, copies=0;
    if (valid) {
        // Count only discriminatory index pairs. A solid fill or a
        // repeated stipple common to both strides gives no evidence.
        // Respect both the DMA ring and the physical VRAM mirror.
        const uint8_t *v=(const uint8_t *)video;
        // Additional evidence when two pages of the same overscan
        // image occupy the VGA scan. Check only a bounded prefix already
        // visible in the original ring. Ignore flat and periodic fills.
        if (width==640 && vidc_dma_valid(width*height,init,start,end)) {
            unsigned char colours[256]={0};
            for (unsigned i=0;i+17<width*height-bytes;i+=67) {
                unsigned a=init+i, b=a+width, c=a+bytes;
                if (a>=end) a=start+(a-end);
                if (b>=end) b=start+(b-end);
                if (c>=end) c=start+(c-end);
                unsigned x=v[a&(2*MIB-1)];
                if (x==v[b&(2*MIB-1)]) continue;
                detail++;
                unsigned equal=x==v[c&(2*MIB-1)];
                repeat+=equal;
                // Adjacent rows in a gradient need not share indices.
                // A second, identical page of textured data is separate
                // evidence. Require unequal horizontal neighbours and
                // eight distinct colours to reject simple stipple.
                a=init+i+17;
                c=a+bytes;
                if (a>=end) a=start+(a-end);
                if (c>=end) c=start+(c-end);
                unsigned other=v[a&(2*MIB-1)];
                if (x==other) continue;
                pairs++;
                if (equal && other==v[c&(2*MIB-1)]) {
                    copies++;
                    if (!colours[x]) { colours[x]=1; distinct++; }
                }
            }
        }
        for (unsigned i=0;i<bytes-pitch;i+=97) {
            unsigned a=init+i, b=a+width, c=a+pitch;
            if (a>=end) a=start+(a-end);
            if (b>=end) b=start+(b-end);
            if (c>=end) c=start+(c-end);
            unsigned x=v[a&(2*MIB-1)], y=v[b&(2*MIB-1)], z=v[c&(2*MIB-1)];
            normal+=x==y && x!=z;
            match+=x==z && x!=y;
            duplicate+=x==y && x==z;
        }
    }
    unsigned previous=p->pitch;
    int twins=pairs>=48 && distinct>=8 && copies*5>=pairs*4 && repeat*4>=detail*3;
    int rows=match>=48 && (match>2*normal ||
                           (detail>=48 && repeat*4>=detail*3 && match>normal));
    if (!p->pitch) {
        if (twins || rows) {
            if (++p->votes>=2) p->pitch=pitch;
        } else p->votes=0;
    } else if (!twins && normal>=24 && normal>match) {
        p->pitch=p->votes=0;
    }
    // Report once per two seconds and immediately on a layout change.
    if (now>=p->pitch_log_ms || previous!=p->pitch) {
        printf("HDMI pitch raster=%ux%u bpp=%u scan=%ux%u agree=%u/%u same=%u repeat=%u/%u "
               "pairs=%u/%u colours=%u INIT=%08x START=%08x END=%08x DATA=%08x W32=%llu W8=%u "
               "min_pa=%08x max_pa=%08x pc=%08x\n",
               width,height,vidc_depth(display.raw[0xe0]),p->pitch?p->pitch:width,
               p->pitch?288:height,match,normal,duplicate,repeat,detail,copies,pairs,distinct,video_addr[3],start,
               video_addr[1],display.raw[0xf0],pitch_trace.words,pitch_trace.bytes,
               pitch_trace.high ? VRAM+pitch_trace.low : 0,
               pitch_trace.high ? VRAM+pitch_trace.high-1 : 0,last_store_pc);
        pitch_trace.words=pitch_trace.bytes=pitch_trace.high=0;
        pitch_trace.low=2*MIB;
        p->pitch_log_ms=now+2000;
    }
    return p->pitch;
}

#include "rpc_modes87.h"
#include "rpc_index88.h"

// Only present between interpreter batches. The audio checks below use
// the same elapsed-time service as the interpreter, independent of tickets.
static void hdmi_update(struct hdmi_port *p, unsigned long long now)
{
    uint32_t status = p->status[0], tick = status >> 24;
    if (p->status[1] != IB_ID) {
        hdmi_detach(p,"RPC46 signature lost");
        return;
    }
    if (p->sent && p->sent != p->accepted) {
        if ((status & IB_MASK) == p->sent) {
            if (p->delta != HDMI_OTHER) {
                hdmi_motion_ack84(p,tick,now);
                hdmi_motion_ack(p,now);
            }
            if (p->indexed88) {
                ++p->ack88;
                p->changed88+=p->delta88;
            }
            p->accepted = p->sent;
            if (!p->acknowledgements++)
                printf("FPGA ACK=%06x steps=%llu\n", p->sent,steps);
        } else if (now - p->published_ms > 1000) {
            hdmi_detach(p,"No FPGA ACK");
            return;
        }
    }
    if (tick == p->tick) return;
    p->tick = tick;
    p->heartbeat_ms = now;

    if (hdmi_stop || p->sent != p->accepted) return;
    p->delta88=0;
    static uint32_t frame[RGB_SVGA_WORDS];
    unsigned long long started = p->scaled && p->width == 320 && p->height == 480 &&
                                 p->bpp == 16 ? rpc_now() : 0;
    unsigned converted = 0, prior_transport=p->transport;
    p->rgb_pixels = 0;
    // Do not expand an unchanged desktop or compare it against DDR shadows
    // every refresh. The pointer bitmap can change independently in RAM.
    static uint32_t dma[4], saved_addr;
    static uint8_t saved_ctrl, shape[512];
    static unsigned long long stores, writes;
    struct cursor_view c = cursor_view();
    unsigned length = c.shape ? (unsigned)c.height*8 : 0;
    // RAM-backed display writes do not participate in the VRAM dirty map.
    uint32_t init = video_addr[3] & 0x1fffffffu;
    unsigned old_pitch=p->pitch, pitch=pitch_trace.enabled ? hdmi_pitch(p,now) : 0;
    // A demo can spend several refreshes drawing the next page. Ignore
    // off-screen stores only for the last contiguous VRAM scan. A flip,
    // mode, palette or pointer change still invalidates it independently.
    if (stores != vram_writes && p->visible_pages &&
        !memchr(vram_dirty + p->first_page,1,p->visible_pages))
        stores = vram_writes;
    if (old_pitch!=pitch ||
        !p->bpp || vidc_dram(init) || stores != vram_writes || writes != display.writes ||
        saved_ctrl != video_ctrl || saved_addr != cursor.addr ||
        memcmp(video_addr,dma,sizeof dma) || length > sizeof shape ||
        (length && memcmp(shape,c.shape,length))) {
        unsigned prior_index88=p->indexed88;
        p->indexed88=0;
        unsigned bpp, transport = VGA_MODE, scaled = 0;
        if (pitch) {
            p->direct=0;
            bpp=vidc_raster(frame,pitch);
            scaled=bpp!=0;
        } else {
            bpp = 0;
            if (vidc_depth(display.raw[0xe0]) > 8) {
                if (!started) started = rpc_now();
                bpp = hdmi_rgb(p,frame,c,&converted);
                if (bpp && p->direct_width == 320) {
                    scaled=1;
                    if (p->vidc16) transport=VIDC16_MODE;
                }
                else if (bpp) {
                    transport = hdmi_svga(p) ? RGB_SVGA_MODE : RGB_VGA_MODE;
                    p->rgb_pixels = converted;
                }
            }
            if (!bpp) {
                bpp=hdmi_vga(p,frame,c);
                if (bpp && hdmi_svga(p)) transport=SVGA_MODE;
            }
        }
        if (!bpp) {
            bpp = vidc_frame(frame);
            if (!bpp) bpp=vidc_packed320(frame,c);
            if (bpp) transport = IB_MODE;
            else {
                bpp=hdmi_index88(p,frame,c,prior_index88);
                if (!bpp) bpp = hdmi_scale87(p,frame,c,&transport,
                                   saved_ctrl==video_ctrl && !memcmp(video_addr,dma,sizeof dma));
                scaled = bpp != 0;
            }
        }
        unsigned width = (display.raw[0x84] & 0x3ffe) - (display.raw[0x83] & 0x3ffe);
        unsigned height = (display.raw[0x94] & 0x1fff) - (display.raw[0x93] & 0x1fff);
        if (pitch && bpp) { width=pitch; height=288; }
        if (!bpp) {
            // After the first valid frame, continue sending a black field
            // while blanked. The FPGA gates audio and input on live tickets.
            if (!p->transport) return;
            if (p->transport != IB_MODE) transport = p->transport;
            // The guest may first disable DMA and only later select a
            // rejected mode. Log each new cause once per blank interval.
            enum { OFF, GEOMETRY, DEPTH, SOURCE, RING };
            static const char *const reason[] = {"off","geometry","depth","source","ring"};
            static unsigned seen;
            unsigned depth = vidc_depth(display.raw[0xe0]);
            unsigned why = RING;
            if (!(video_ctrl & 0x20) || !display.raw[0xe0]) why = OFF;
            else if (!depth) why = DEPTH;
            else if (display.bounds != 15 || width < 128 || width > 2048 ||
                     height < 96 || height > 2048 || ((width * depth) & 7)) why = GEOMETRY;
            else if (!vidc_dram(init) && init - VRAM >= 16*MIB) why = SOURCE;
            if (p->bpp) {
                seen = 0;
                memset(frame,0,sizeof frame);
            }
            if (!(seen & (1u << why))) {
                seen |= 1u << why;
                printf("HDMI blank H=%u..%u V=%u..%u CTRL=%08x VIDCR=%02x "
                       "INIT=%08x START=%08x END=%08x steps=%llu reason=%s\n",
                       display.raw[0x83]&0x3ffe,display.raw[0x84]&0x3ffe,
                       display.raw[0x93]&0x1fff,display.raw[0x94]&0x1fff,
                       display.raw[0xe0],video_ctrl,video_addr[3],video_addr[2],video_addr[1],
                       steps,reason[why]);
            }
            width = height = 0;
        } else if (width != p->width || height != p->height ||
                   bpp != p->bpp || scaled != p->scaled || saved_ctrl != video_ctrl ||
                   vidc_dram(init) != vidc_dram(dma[3] & 0x1fffffffu)) {
            printf("HDMI VIDC20 %ux%u %ubpp steps=%llu output=%s\n",
                   width,height,bpp,steps,transport==IB_MODE && width==320 ? "packed-640x256" :
                   transport==VIDC16_MODE ? "vidc16-640x480" :
                   scaled && transport==RGB_SVGA_MODE ? "scaled-rgb-800x600" :
                   scaled && transport==RGB_VGA_MODE ? "scaled-rgb-640x480" :
                   scaled ? "scaled-640x480" : "native");
            printf("HDMI DMA %s stride=%u transfer=%u CTRL=%08x DATA=%08x "
                   "VIDCR=%02x INIT=%08x START=%08x END=%08x wrap=%u "
                   "HCR=%08x VCR=%08x SYNTH=%08x\n",
                   vidc_dram(init) ? "DRAM" : "VRAM",width*bpp/8,vidc_transfer(init),
                   display.raw[0xe0],display.raw[0xf0],video_ctrl,video_addr[3],
                   video_addr[2],video_addr[1],width*height*bpp/8 > vidc_end(init)-init,
                   display.raw[0x80],display.raw[0x90],display.raw[0xd0]);
        }
        // Cover both partial pages. On wrap or DRAM keep the conservative
        // full-frame path. Aligned VRAM paths have already cleared their
        // dirty bits. The raw RGB snapshot can also cover unaligned VRAM.
        unsigned bytes = width*height*bpp/8, offset = init & (2*MIB-1);
        p->visible_pages = 0;
        if (bpp && init - VRAM < 16*MIB && init + bytes <= vidc_end(init) &&
            offset + bytes <= 2*MIB) {
            p->first_page = offset >> 10;
            p->visible_pages = ((offset + bytes + 1023) >> 10) - p->first_page;
            if (!p->direct || (bpp>8 && !p->direct_linear))
                memset(vram_dirty + p->first_page,0,p->visible_pages);
        }
        p->width = width;
        p->height = height;
        p->bpp = bpp;
        p->scaled = scaled;
        p->transport = transport;
        stores = vram_writes;
        writes = display.writes;
        saved_ctrl = video_ctrl;
        saved_addr = cursor.addr;
        memcpy(dma,video_addr,sizeof dma);
        if (length && length <= sizeof shape) memcpy(shape,c.shape,length);
        p->fresh = 0;
    }
    if (!p->transport || hdmi_stop) return;
    unsigned ticket = hdmi_ticket(p->status[IB_HEADER],status);
    unsigned bank = ticket & 1;
    if (p->scaled && p->width == 320 && p->height == 480 && p->bpp == 16 &&
        (p->transport == VGA_MODE || p->transport == VIDC16_MODE)) {
        p->delta = prior_transport==p->transport && p->delta != HDMI_OTHER && p->accepted &&
                   (status & IB_MASK) == p->accepted ? HDMI_REPEAT : HDMI_FIRST;
        p->sent_init84=vidinit_changes84;
#ifdef RPC_MOTION86
        p->sent_addr86=init;
#endif
    } else p->delta = HDMI_OTHER;
    if (!(p->fresh & (1u << bank))) {
        unsigned words = p->transport == RGB_SVGA_MODE ? RGB_SVGA_WORDS :
                         p->transport == RGB_VGA_MODE ? RGB_VGA_WORDS :
                         p->transport == SVGA_MODE ? SVGA_WORDS :
                         p->transport == VIDC16_MODE ? VIDC16_WORDS :
                         p->transport == VGA_MODE ? VGA_WORDS : IB_WORDS;
        if (p->scaled && p->width == 320 && p->height == 480 && p->bpp == 16)
            hdmi_audio_begin(p);
        hdmi_copy(p,bank,frame,words);
        p->fresh |= 1u << bank;
    }
    hdmi_fence();
    p->status[IB_HEADER] = p->transport | ticket;
    hdmi_fence();
    p->sent = ticket;
    p->published_ms = now;
    if (p->render_active) {
        hdmi_audio_check(p);
        p->render_active = 0;
    }
    if (p->scaled && p->width == 320 && p->height == 480 && p->bpp == 16) {
        p->scale_hz = rpc_flyback_hz();
        unsigned long long finished = rpc_now();
        unsigned long long elapsed = finished-started;
        rpc_irq77_settle(p,finished);
        if (converted == 320*480) ++p->scale_full;
        else if (converted) ++p->scale_partial;
        else ++p->scale_skip;
        p->scale_pixels += converted;
        p->scale_ticks += elapsed;
        if (elapsed > p->scale_peak) p->scale_peak = elapsed;
    } else if (p->rgb_pixels && p->rgb_pixels == p->width*p->height) {
        unsigned long long elapsed = rpc_now()-started;
        p->rgb_full++;
        p->rgb_ticks += elapsed;
        if (elapsed > p->rgb_peak) p->rgb_peak = elapsed;
    }
}

#include "rpc_probe.h"

#ifndef RPC_BASE78
static struct {
    unsigned enabled,scene_polls,scene_skipped,catchup_start;
} cadence79;
#endif

// Live SA-110 only. The caller never enters this mode in the bootstrap,
// chart, reference or FPGA simulation paths. One slice is 200 instructions.
static void rpc_cadence_start(uint64_t now)
{
    const char *opt=getenv("RISCPC_CADENCE");
    cadence.enabled=rpc_profile->cpu==CPUModel_SA110 && !rpc_batch.reference &&
        !rpc_batch.old_burst && !rpc_batch.no_native && (!opt || strcmp(opt,"1"));
    cadence.legacy=opt && !strcmp(opt,"3");
    cadence.idle_pcm=cadence.enabled && !cadence.legacy && (!opt || strcmp(opt,"5"));
    const char *base=getenv("RISCPC_BASE74");
    cadence.quiet75=cadence.idle_pcm && (!base || strcmp(base,"1"));
#ifndef RPC_BASE78
    // RISCPC_CADENCE=7 keeps the original seven-slice desktop policy.
    cadence79.enabled=cadence.quiet75 && (!opt || strcmp(opt,"7"));
#endif
    cadence.remaining=cadence.skipped=cadence.io=0;
    cadence.last=now;
    printf("Host cadence slice=200 max_slices=%u idle_pcm=%u\n",
           !cadence.enabled ? 1 : cadence.legacy ? 3 : cadence.quiet75 ? RPC_CADENCE_MAX : 5,
           cadence.idle_pcm);
}

// In the last 90 ticks before PCM service the normal policy has no
// room left to skip even one host poll. On a silent desktop pay the
// elapsed part of a held bank now instead of polling repeatedly until
// the deadline. Do not advance to an estimated time or extend a deadline.
// For dt < 250, (dt*3 + carry)/125 <= 6. Keep another six frames clear
// of the next RAM probe or bank completion. This can only add silence
// to the output ring and credit to a hold, never consume guest samples.
static inline int rpc_idle_hold(const struct rpc_audio *a,uint64_t tick)
{
    if (!cadence.idle_pcm || rpc_stream_active || !rpc_realtime || cadence.io ||
        arm.event || (arm.mode&15)==IRQ || (arm.mode&15)==FIQ ||
        !a->hold || !a->serial || !a->remaining || a->playing || a->queued ||
        a->fade_in || a->fade_out || a->retry || a->delay || a->debt ||
        tick-a->last_input<2000000 || !sd0.initialized || !(sd0.control&0x20) ||
        sd0.generation!=a->generation || sd0.hz!=20833 || a->hz!=sd0.hz)
        return 0;
    unsigned limit=a->probed ? a->hold : a->hold*3/4;
    return a->credit+12<limit;
}

// Only the two indexed desktop modes. RISC OS changes these registers
// through clock barriers, so a mode switch interrupts an admitted group.
static inline int rpc_quiet_screen75(void)
{
    if (!cadence.quiet75 || !(video_ctrl&0x20) || display.bounds!=15 ||
        vidc_depth(display.raw[0xe0])!=8) return 0;
    unsigned w=(display.raw[0x84]&0x3ffe)-(display.raw[0x83]&0x3ffe);
    unsigned h=(display.raw[0x94]&0x1fff)-(display.raw[0x93]&0x1fff);
    return (w==800 && h==600) || (w==640 && h==480);
}

static inline void rpc_cadence_audio(struct rpc_audio *a,uint64_t tick)
{
    uint64_t age=tick-a->tick;
    if (age<250) {
        // Pay a short silent period before planning the next group.
        // The twelve-frame guard still covers two 125 us periods.
        if (age<96 || (age<160 && !rpc_quiet_screen75()) || !rpc_idle_hold(a,tick)) return;
        if (probe_running==PROBE_DESKTOP) ++cadence.stats.early_pcm;
    }
    rpc_audio_service(a,tick);
}

// Recheck activity even between adjacent slices. Each complete arm_exec
// retains its own IRQ, keyboard, floppy and IDE handling. A live interrupt,
// an I/O access or a new request ends the group at this very boundary.
static inline int rpc_cadence_skip(void)
{
    if (!cadence.remaining || cadence.io || arm.event || rpc_batch.trace ||
        (arm.mode&15)==IRQ || (arm.mode&15)==FIQ || hdmi_stop || rpc_hid.nedge ||
        !rpc_devices_idle())
        return 0;
    --cadence.remaining;
    ++cadence.skipped;
    return 1;
}

// T0/T1 expire just after count reaches zero. The 60 Hz field rate
// bounds both video modes. Reserve the entire group, including the
// final slice that samples the clock, before the next timer or link event.
static inline int rpc_cadence_room(uint64_t until_io,unsigned margin)
{
    return clocks[0].count>=margin && clocks[1].count>=margin &&
           rpc_field_phase<200000-6*margin && (!flyback || frame_ticks<2000-margin) &&
           until_io>margin;
}

#ifndef RPC_BASE78
// Only the known 60 Hz 320x480/16 timing and a fully primed stream.
// During a 10 ms SD0 hold the next action is a RAM probe or snapshot.
// Stay two service periods clear of both, and keep the normal PCM clock
// even while the FPGA drains an already populated output queue.
static inline int rpc_stream_hold79(const struct rpc_audio *a)
{
    if (!cadence79.enabled || !rpc_stream_active || !rpc_realtime ||
        !a->playing || a->queued<2*PCM_FADE || a->fade_in || a->debt || a->delay ||
        !a->serial || a->remaining!=440 || a->hold!=PCM_RATE/100 ||
        !sd0.initialized || !(sd0.control&0x20) || sd0.programming ||
        (sd0.status&IOMD_DMA_STATUS_INTERRUPT) || a->generation!=sd0.generation ||
        sd0.hz!=41666 || a->hz!=sd0.hz) return 0;
    unsigned limit=a->probed ? a->hold : a->hold*3/4;
    return a->credit+12<limit &&
           (display.raw[0x84]&0x3ffe)-(display.raw[0x83]&0x3ffe)==320 &&
           rpc_flyback_hz()==60;
}
#endif

// All limits are in 500 ns ticks. An estimated duration only selects
// the next poll. The host can still be descheduled. Charge such a span
// in full and do not group again immediately after a slow interval.
static inline void rpc_cadence_next(uint64_t tick,uint64_t next_io,const struct rpc_audio *pcm)
{
    unsigned n=cadence.skipped+1, io=cadence.io;
    uint64_t dt=tick-cadence.last;
    cadence.last=tick;
    cadence.remaining=cadence.skipped=cadence.io=0;
    if (probe_running==PROBE_DESKTOP) {
        struct rpc_cadence_stats *s=&cadence.stats;
        ++s->groups[n-1];
        if (dt>s->peak) s->peak=dt;
        if (n>1 && dt>s->group_peak) s->group_peak=dt;
        if (dt>56*n) ++s->slow;
    }
#ifndef RPC_BASE78
    if (probe_running==PROBE_SCENE78) {
        ++cadence79.scene_polls;
        cadence79.scene_skipped+=n-1;
    }
#endif
    if (!cadence.enabled || dt>56*n || io || arm.event ||
        pcm->fade_out || pcm->retry || tick>=next_io) return;
    unsigned fast=dt<=40*n;
    uint64_t age=tick-pcm->tick, until_io=next_io-tick;
    if (pcm->playing || pcm->queued) {
#ifndef RPC_BASE78
        // Budget one 45 us slice and 21 us for each other slice. The
        // final poll may be due for PCM but must precede every other
        // deadline. Never pay an active bank early.
        if (fast && age<160 && rpc_stream_hold79(pcm)) {
            unsigned skip=1+(age<118)+(age<76)+(age<34);
            if (rpc_cadence_room(until_io,90+42*skip)) cadence.remaining=skip;
            else if (skip>1 && rpc_cadence_room(until_io,132)) cadence.remaining=1;
        }
#endif
        return;
    }
#ifndef RPC_BASE78
    // A held silent desktop bank has spare room even at 20..28 us per
    // slice. Three deferred checks at 35 us still fit before PCM is due.
    if (!fast && !age && cadence79.enabled && rpc_quiet_screen75() &&
        rpc_idle_hold(pcm,tick) && rpc_cadence_room(until_io,4*70)) {
        cadence.remaining=3;
        return;
    }
#endif
    if (fast && !cadence.legacy && !rpc_stream_active) {
        // A fresh PCM service is mandatory for a seven-slice group.
        // Six skipped boundaries of up to 40 ticks each still precede
        // the normal 250 tick PCM poll. The idle guard also keeps the
        // next RAM probe and capture beyond 500 ticks, even if a single
        // slice is slow. Timers, flyback and link reserve all 7 slices.
        if (!age && rpc_quiet_screen75() && rpc_idle_hold(pcm,tick) &&
            rpc_cadence_room(until_io,48*RPC_CADENCE_MAX)) {
            cadence.remaining=RPC_CADENCE_MAX-1;
            return;
        }
        // A quiet slice took at most 20 us on average. Budget 24 us
        // per slice for timers and the link. Audio is checked on the
        // final slice, so only skipped polls must precede its 125 us
        // deadline. Allow one of them to cost 45 us and the rest 21 us.
        if (age>=250-90) return;
        unsigned skip=1+(age<250-132)+(age<250-174)+(age<250-216);
        if (rpc_cadence_room(until_io,48*(skip+1))) cadence.remaining=skip;
        else if (skip>1 && rpc_cadence_room(until_io,96)) {
            cadence.remaining=1;
#ifndef RPC_BASE78
            // Use the available part of the interval near a desktop
            // timer, flyback or link edge. Never reduce the margins.
            if (skip>2 && cadence79.enabled && rpc_quiet_screen75() &&
                rpc_idle_hold(pcm,tick)) {
                if (skip>3 && rpc_cadence_room(until_io,192)) cadence.remaining=3;
                else if (rpc_cadence_room(until_io,144)) cadence.remaining=2;
            }
#endif
        }
        return;
    }
    // Preserve the v65 policy for slower slices and the explicit
    // three-slice setting, including the full PCM margin.
    unsigned margin=fast ? 96 : 140;
    if (age>=250-margin || !rpc_cadence_room(until_io,margin)) return;
    cadence.remaining=1;
    if (fast && age<250-140 && rpc_cadence_room(until_io,140)) cadence.remaining=2;
}

static void rpc_cadence_report(void)
{
    const struct rpc_cadence_stats *s=&cadence.stats;
    unsigned omitted=0,slices=0;
    for (unsigned i=0;i<RPC_CADENCE_MAX;i++) {
        omitted+=i*s->groups[i];
        slices+=(i+1)*s->groups[i];
    }
    // Extra catch-up calls are debited here. Existing timer writes and
    // unrelated wall-clock queries are not host polling opportunities.
    if (slices) printf("CPU cadence single=%u double=%u triple=%u quad=%u quint=%u catchups=%u "
                       "saved=%.1f%% slow=%u max_us=%llu grouped_max_us=%llu early_pcm=%u "
                       "six=%u seven=%u\n",
        s->groups[0],s->groups[1],s->groups[2],s->groups[3],s->groups[4],s->catchups,
        100.0*(omitted-s->catchups)/slices,s->slow,
        (unsigned long long)(s->peak/2),(unsigned long long)(s->group_peak/2),s->early_pcm,
        s->groups[5],s->groups[6]);
}

// Cumulative totals at desktop windows and stream boundaries. Limit new
// messages inside a stream to one per ten ordinary reporting intervals.
static int rpc_jit78_report(unsigned periodic)
{
#ifdef RPC_LOOPS78
    static unsigned interval, loops, loads, branches;
    if (periodic && ++interval<10) return 0;
    interval=0;
    if (!(rpc_loops78|rpc_loads78|rpc_branches78) ||
        (loops==rpc_loops78 && loads==rpc_loads78 && branches==rpc_branches78)) return 0;
    loops=rpc_loops78;
    loads=rpc_loads78;
    branches=rpc_branches78;
#if defined(RPC_PATH79) && !defined(RPC_BASE78)
    printf("Paths79 joins=%u products=%u calls=%u\n",rpc_joins79,rpc_products79,rpc_calls79);
#endif
    printf("JIT78 loops=%u loads=%u branches=%u\n",loops,loads,branches);
    return 1;
#else
    (void)periodic;
    return 0;
#endif
}

// One complete 30 s window per live 8bpp desktop geometry, independent of the test
// program, boot phase, reporting interval and any brief mode transitions.
// A matching video mode alone cannot identify the foreground application.
struct rpc_window {
    unsigned long long ms, total, ack;
    unsigned native, polls, events, phase, width;
};
static void rpc_measure(struct rpc_window *w,const struct hdmi_port *p,
                        unsigned long long now)
{
    if (!rpc_realtime || rpc_stream_active || !wimp_init || !(wimp_poll || wimp_idle) ||
        !((p->width==640 && p->height==480) ||
          (p->width==800 && p->height==600 && p->transport==SVGA_MODE)) ||
        (w->ms && p->width!=w->width) || p->bpp!=8 || !p->acknowledgements) {
        if (probe_running==PROBE_DESKTOP) {
            probe_finish(now-w->ms,wimp_poll+wimp_idle-w->polls,p->keys+p->mouse-w->events,0);
            w->phase=2;
        }
        // Preserve the initial desktop sample even when later returning
        // from an application to the same resolution.
        if (w->phase==2 && w->ms) puts("Desktop series ended mode");
        w->ms=0;
        return;
    }
    unsigned long long elapsed=now-w->ms;
    if (w->ms && elapsed<(w->phase==0 ? 15000 : w->phase==1 ? 20000 : 30000)) return;
    unsigned long long delta=steps-w->total;
    unsigned polls=wimp_poll+wimp_idle, events=p->keys+p->mouse;
    // Let the desktop settle, sample once and only then start scoring.
    // No profiling interval is ever emitted as a Desktop window.
    if (!w->ms && !w->phase) {
        const char *setting=getenv("RISCPC_PROFILE");
        if (rpc_batch.reference || rpc_batch.no_native || rpc_batch.old_burst ||
            (setting && !strcmp(setting,"0"))) w->phase=2;
    } else if (w->ms && !w->phase) {
        if (probe_begin()) {
            memset(&cadence.stats,0,sizeof cadence.stats);
            w->phase=1; puts("CPU sampling started");
        }
        else { w->phase=2; puts("CPU sampling unavailable"); }
    } else if (w->phase==1) {
        probe_finish(elapsed,polls-w->polls,events-w->events,p->acknowledgements!=w->ack);
        rpc_cadence_report();
        w->phase=2;
    } else if (w->ms && delta && p->acknowledgements!=w->ack)
        printf("Desktop window ms=%llu steps=%llu MIPS=%.3f native=%.1f%% "
               "ACK_fps=%.2f polls=%u input=%u screen=%ux%u/8\n",
               elapsed,delta,delta/(1000.0*elapsed),
               100.0*(rpc_batch.translated-w->native)/delta,
               1000.0*(p->acknowledgements-w->ack)/elapsed,
               polls-w->polls,events-w->events,p->width,p->height);
    else if (w->ms) puts("Desktop series ended gap");
    if (w->phase==2 && w->ms) rpc_jit78_report(0);
    *w=(struct rpc_window){now,steps,p->acknowledgements,
                           rpc_batch.translated,polls,events,w->phase,p->width};
}

// A stream can begin many seconds before the first nonzero PCM frame.
// Split ACK intervals at the 1 ms host poll that observes this change.
// Timestamps describe PCM submission, not the physical speaker or HDMI.
struct rpc_scene75 {
    uint64_t start, first, last, audible;
    unsigned active, signal;
};

static void rpc_motion75_report(struct hdmi_port *p,const struct rpc_scene75 *scene)
{
    struct hdmi_motion *m=&p->motion;
    if (!m->first && !m->changed && !m->repeat) return;
    const char *phase=!scene->active ? "outside" : scene->signal ? "play" : "lead";
    printf("Motion75 ms=%llu first=%u changed=%u repeat=%u peak_ms=%llu phase=%s\n",
           m->ms,m->first,m->changed,m->repeat,m->peak_ms,phase);
    const struct hdmi_motion84 *v=&p->motion84;
    printf("Motion84 phase=%s vidinit=%llu multi=%u between=%llu same_addr=%u "
           "ack_max_ms=%llu ack_gt25=%u vb_extra=%u vb_unknown=%u\n",
           phase,(unsigned long long)v->vidinit,v->multi,(unsigned long long)v->between,
           v->same_addr,v->ack_max_ms,v->ack_gt25,v->vb_extra,v->vb_unknown);
#ifdef RPC_MOTION86
    const struct hdmi_motion86 *q=&p->motion86;
    if (scene->active && scene->signal)
        printf("Motion86 phase=play flip_change=%u flip_same=%u steady_change=%u "
               "steady_same=%u roundtrip=%u peak_ms=%llu start_ms=%llu end_ms=%llu\n",
               q->flip_change,q->flip_same,q->steady_change,q->steady_same,q->roundtrip,
               q->peak,q->start,q->end);
    p->motion86=(struct hdmi_motion86){0};
#endif
    p->motion84=(struct hdmi_motion84){0};
    *m=(struct hdmi_motion){0};
}

static void rpc_scene75_update(struct hdmi_port *p,struct rpc_scene75 *scene,
                               uint64_t now,uint64_t audible,unsigned active)
{
    if (active && !scene->active) {
        rpc_motion75_report(p,scene);
        scene->active=1;
        scene->signal=0;
        scene->start=now;
        scene->first=scene->last=0;
    }
    if (scene->active && audible!=scene->audible) {
        if (!scene->signal) {
            rpc_motion75_report(p,scene);
            scene->first=now;
#ifdef RPC_MOTION86
            p->origin86=now;
#endif
            scene->signal=1;
        }
        scene->last=now;
    }
    scene->audible=audible;
    if (!active && scene->active) {
        rpc_motion75_report(p,scene);
        printf("Sound75 signal=%u lead_ms=%llu span_ms=%llu tail_ms=%llu\n",
               scene->signal,(unsigned long long)(scene->signal ? scene->first-scene->start : 0),
               (unsigned long long)(scene->last-scene->first),
               (unsigned long long)(scene->signal ? now-scene->last : 0));
#ifdef RPC_MOTION86
        p->origin86=0;
#endif
        scene->active=0;
    }
}

// Profile78 only. One diagnostic interval per launch, aligned with the
// first nonzero PCM submission in a 320x480/16 VIDC20 stream. Do not mix
// a later mode, stream or desktop into an interrupted sample.
enum { SCENE78_OFF, SCENE78_ARMED, SCENE78_SAMPLING };
struct rpc_scene78 {
    unsigned state, gaps;
    uint64_t start, ack;
};

static int rpc_scene78_requested(void)
{
    const char *opt=getenv("RISCPC_PROFILE78");
    return opt && !strcmp(opt,"1");
}

static void rpc_scene78_finish(struct rpc_scene78 *sample,const struct hdmi_port *p,
                               uint64_t now,unsigned gaps,unsigned complete)
{
    unsigned count[P_COUNT],summary[P_BASE_COUNT],total;
    int failed=probe_stop(count,&total);
    sample->state=SCENE78_OFF;
    unsigned usable=complete && !failed && total>=100 && p->acknowledgements!=sample->ack;
    rpc_count79_end(1,usable);
    printf("Scene78 profile ms=%llu samples=%u complete=%u usable=%u gaps=%u\n",
           (unsigned long long)(now-sample->start),total,complete,usable,gaps-sample->gaps);
    if (!usable) return;
    probe_totals(count,summary);
    printf("Scene78 samples");
    for (unsigned i=0;i<P_BASE_COUNT;++i) printf(" %s=%u",probe_names[i],summary[i]);
    printf("\nScene78 host");
    for (unsigned i=P_CLOCK;i<P_COUNT;++i) printf(" %s=%u",probe_names[i],count[i]);
    printf(" rest=%u\n",count[P_HOST]);
#ifndef RPC_BASE78
    unsigned skipped=cadence79.scene_skipped, polls=cadence79.scene_polls;
    unsigned extra=cadence.stats.catchups-cadence79.catchup_start;
    if (polls) printf("Cadence79 scene slices=%u polls=%u skipped=%u catchups=%u saved=%.1f%%\n",
        polls+skipped,polls,skipped,extra,100.0*((double)skipped-extra)/(polls+skipped));
#endif
}

static void rpc_scene78_update(struct rpc_scene78 *sample,const struct hdmi_port *p,
                               const struct rpc_scene75 *scene,uint64_t now,unsigned gaps)
{
    unsigned valid=rpc_stream_active && scene->active && scene->signal &&
                   !hdmi_stop && !p->detached && p->width==320 && p->height==480 &&
                   p->bpp==16 && p->transport==VIDC16_MODE;
    if (sample->state==SCENE78_SAMPLING) {
        if (!valid || now-sample->start>=20000)
            rpc_scene78_finish(sample,p,now,gaps,valid);
    } else if (sample->state==SCENE78_ARMED && valid && scene->first==now) {
        if (!probe_start(PROBE_SCENE78)) {
            sample->state=SCENE78_OFF;
            puts("Scene78 timer unavailable");
            return;
        }
        *sample=(struct rpc_scene78){SCENE78_SAMPLING,gaps,now,p->acknowledgements};
#ifndef RPC_BASE78
        cadence79.scene_polls=cadence79.scene_skipped=0;
        cadence79.catchup_start=cadence.stats.catchups;
#endif
        rpc_count79_begin(1);
        puts("Scene78 sampling started");
    }
}

static int hdmi_run(int simulate, int chart)
{
    struct hdmi_port port = {0};
    const char *stride=getenv("RISCPC_STRIDE");
    pitch_trace.enabled=!simulate && !chart && stride && !strcmp(stride,"auto");
    if (pitch_trace.enabled) puts("HDMI pitch overscan probe active");
    static uint32_t mailbox[IB_HEADER+1], buffers[2][RGB_SVGA_WORDS];
    int lock = -1;
    signal(SIGINT,hdmi_interrupt);
    signal(SIGTERM,hdmi_interrupt);
    if (simulate) {
        // The synthetic guest exercises the same publication path in QEMU.
        // No physical mappings, input devices, ROMs or snapshots are needed.
        port.status = mailbox;
        port.vga[0] = port.slot[0] = buffers[0];
        port.vga[1] = port.slot[1] = buffers[1];
        mailbox[1] = IB_ID;
        port.rgb[0] = buffers[0];
        port.rgb[1] = buffers[1];
        mailbox[2] = hdmi_request_svga() ? SVGA_CAP | RGB_CAP : 0;
        mailbox[3] = SVGA_PROFILE_ID;
        unsigned caps = hdmi_caps(mailbox,255);
        port.svga = !!(caps & SVGA_CAP);
        port.rgb_cap = !!(caps & RGB_CAP);
        mailbox[IB_HEADER] = IB_MODE | IB_MASK;
    } else {
        if (!chart && rpc_profile->cpu==CPUModel_SA110) rpc_clock_select();
        lock = hdmi_open(&port);
    }

    if (!simulate && !chart && !hdmi_stop) rpc_fluid_start88();
    unsigned long long then = simulate ? 0 : hdmi_ms();
    unsigned long long prior_steps = 0, prior_ack = 0;
    port.heartbeat_ms = then;
    port.tick = port.status[0] >> 24;
    unsigned batch = 0, prior_t0 = 0, prior_edges = 0;
    unsigned long long prior_bytes = 0, next_io = 0;
    rpc_input_reset();
    struct rpc_audio pcm = {0};
    struct rpc_stream_policy stream = {0};
    const char *profile_opt=getenv("RISCPC_STREAM");
    int auto_stream=!simulate && !chart && rpc_profile->cpu==CPUModel_SA110 &&
        !rpc_batch.reference && !rpc_batch.old_burst && !rpc_batch.no_native &&
        (!profile_opt || strcmp(profile_opt,"0"));
    if (!simulate && !hdmi_stop) {
        if (chart == 1) port.status[PCM_CONTROL] = 0;
        else {
            rpc_pcm_live = 1;
            rpc_audio_start(&pcm,port.pcm,port.status,rpc_now());
            if (!chart) {
                port.audio = &pcm;
                port.irq77_enabled = rpc_irq77_enabled();
            }
            if (chart == 2) rpc_realtime = 1;
            puts("SD0 bank snapshot -> MiSTer 48000 Hz. OSD Sound controls mute.");
        }
    }
    if (!simulate) port.seq = port.status[RPC_HEAD];
    struct rpc_window window = {0};
    struct rpc_scene75 scene = {0};
    struct rpc_scene78 sample = {.state=auto_stream && rpc_scene78_requested()
                                        ? SCENE78_ARMED : SCENE78_OFF};
#ifdef RPC_CACHE85
    unsigned reuse85=0,avoid85=0,pool85=0,rebuilt85=0;
#endif
    unsigned prior_blocks=0, prior_evictions=0, prior_modified=0, prior_guards=0, prior_links=0, prior_chains=0;
    unsigned prior_quiet = rpc_batch.quiet;
    unsigned watched0=0, revoked0=0, masked0=0;
    unsigned kept0=0, busy0=0, loads0=0;
    unsigned fast_vram0=0, fast_alias0=0, native_vram0=0, native_stm0=0;
    unsigned stream_hits0=0;
    unsigned defer0=0, tail0=0, cold0=0, miss0=0, empty0=0;
    unsigned handoff0=0, calls0=0, returns0=0, psr0=0;
    unsigned fpa0=fpa_traps, stm0=vram_batches, swi0=swi_entries;
    unsigned prior_native = rpc_batch.translated;
    unsigned prior_fast = rpc_batch.accelerated;
    if (!simulate && !chart) {
        const char *opt=getenv("RISCPC_BOOT_POLL");
        boot_timer.enabled=rpc_profile->cpu==CPUModel_SA110 &&
            !rpc_batch.reference && !rpc_batch.old_burst && !rpc_batch.no_native &&
            (!opt || strcmp(opt,"0"));
        boot_timer.start_tick=rpc_now();
    }
    while (!hdmi_stop) {
        if (chart) {
            unsigned long long now = hdmi_ms();
            if (!hdmi_online(&port,now)) break;
            hdmi_update(&port,now);
            if (hdmi_stop) break;
            if (chart == 2) {
                if (now - then >= 2000) {
                    printf("SD0 test PCM_nonzero=%llu PCM_starved=%llu PCM_late=%u\n",
                           pcm.audible,pcm.stalled,pcm.late);
                    break;
                }
                rpc_audio_demo((unsigned)(now - then));
                rpc_audio_tick(&pcm,rpc_now());
            }
            usleep(1000);
            continue;
        }
        probe_mark(P_CPU);
        if (arm_exec() != 200) stop("early return",current);
        probe_mark(P_HOST);
        ++batch;
        if (batch == 5000) {
            desktop_probe();
            batch = 0;
        }
        if (simulate && batch % 100) continue;
        if (simulate && !batch)
            mailbox[0] = ((mailbox[0] + (1u<<24)) & 0xff000000u) |
                         (mailbox[IB_HEADER] & IB_MASK);
        unsigned long long now;
        if (simulate) {
            now = steps/20000;
        } else {
            if (rpc_cadence_skip()) continue;
            probe_mark(P_CLOCK);
            unsigned long long tick = rpc_now();
            if (tick >= next_io) {
                probe_mark(P_LINK);
                if (!hdmi_online(&port,tick/2000)) break;
            }
            probe_mark(P_AUDIO);
            rpc_cadence_audio(&pcm,tick);
            if (rpc_realtime) {
                probe_mark(P_SYNC);
                rpc_sync(tick);
                probe_mark(P_HOST);
                rpc_cadence_next(tick,next_io,&pcm);
            } else if ((wimp_poll || wimp_idle) &&
                       (!desktop.started || desktop.consumed == DESKTOP_BYTES ||
                        desktop.cancelled)) {
                // Preserve boot-time polling and the proven CLI sequence.
                // Discard input queued before the Wimp acquired focus.
                rpc_last_tick = tick;
                rpc_drain(&port);
                if (hdmi_stop) break;
                rpc_realtime = 1;
                boot_timer.enabled=0;
                rpc_batch.boot_poll=0;
                unsigned long long ready=rpc_now();
                rpc_cadence_start(ready);
                if (boot_timer.first_poll_tick>=boot_timer.start_tick &&
                    ready>=boot_timer.first_poll_tick)
                    printf("Boot timing first_poll_ms=%llu ready_ms=%llu steps=%llu "
                           "timer_laps=%llu timer_steps=%llu\n",
                           (boot_timer.first_poll_tick-boot_timer.start_tick)/2000,
                           (ready-boot_timer.start_tick)/2000,steps,
                           boot_timer.laps,4*boot_timer.laps);
                rpc_reserve_report("wimp");
                rpc_rma_sample("wimp",1);
                puts("Wimp ready. Desktop clock and MiSTer input active.");
            }
            if (tick < next_io) continue;
            next_io = tick + 2000; // poll the link every 1 ms
            now = tick/2000;
            probe_mark(P_LINK);
            rpc_drain(&port);
            if (hdmi_stop) break;
            rpc_fast88=auto_stream && rpc_realtime && port.width==320 && port.bpp==8;
            if (midi_panic88) rpc_fluid_poll88();
            if (auto_stream && rpc_realtime) {
                unsigned hz=sd0.initialized && (sd0.control&0x20) && pcm.serial ? pcm.hz : 0;
                unsigned next=rpc_stream_detect(&stream,(uint32_t)now,wimp_poll+wimp_idle,
                                                hz,pcm.captured,(uint32_t)pcm.audible);
                rpc_scene75_update(&port,&scene,now,pcm.audible,next);
                if (next!=rpc_stream_active) {
                    cadence.remaining=0;
                    if (next) rpc_count79_begin(2);
                    else rpc_count79_end(2,1);
                    rpc_stream_mode(next);
                    rpc_rma_sample(next ? "stream_on":"stream_off",1);
                    printf("CPU stream active=%u hz=%u ms=%llu gaps=%u steps=%llu\n",
                           next,hz,now,pcm.gaps,steps);
                    rpc_jit78_report(0);
                }
            }
        }
        probe_mark(P_VIDEO);
        hdmi_update(&port,now);
        probe_mark(P_HOST);
        if (!simulate) rpc_measure(&window,&port,now);
        if (sample.state) rpc_scene78_update(&sample,&port,&scene,now,pcm.gaps);
        if (simulate == 2 && steps == 5000000) {
            uint32_t *last = buffers[port.accepted&1];
            unsigned sum = 1;
            for (unsigned i = 16; i < 256; ++i)
                if (i != 0x3f) sum += bus.ram[i];
            if (!port.acknowledgements || (mailbox[IB_HEADER] >> 24) != 0x44 ||
                port.acknowledgements != 4 || port.scaled ||
                !wimp_init || !wimp_poll || !wimp_idle || desktop.started ||
                bus.ram[0xc5] != (rpc_multisync ? 4 : 12) || bus.ram[0x14] != 28 || bus.ram[0xf9] != 10 ||
                bus.ram[0x3f] != (uint8_t)sum || port.bpp != 8 || port.height != 480)
                fatal("Synthetic VGA boot mismatch\n");
            for (unsigned i = 0; i < 640*480; ++i)
                if (((uint8_t *)last)[i] != (uint8_t)i) fatal("VGA pixel %u\n",i);
            for (unsigned i = 0; i < 256; ++i)
                if (last[76800+i] != ((i<<16) | ((i^0x5a)<<8) | (255-i)))
                    fatal("VGA palette %u\n",i);
            puts("PASS: synthetic Mode 28, volatile CMOS, Wimp, 307200 pixels and 256 colours");
            return 0;
        }
        if (simulate && steps == 90000000) {
            uint32_t *last = buffers[port.accepted&1];
            if (!port.acknowledgements || (mailbox[IB_HEADER] >> 24) != 0x42 ||
                !wimp_init || !wimp_poll || !wimp_idle || desktop.consumed != DESKTOP_BYTES ||
                (last[0]&255) != 0x11 || last[20481] != 0xffffff ||
                (last[80] >> 16 & 0xfff) != 0xfed)
                fatal("Synthetic desktop or frame mismatch\n");
            puts("PASS: simulated link, guest keyboard, Wimp, cursor and indexed scanout");
            return 0;
        }
        if (!simulate && now-then >= 2000) {
            double ms = (double)(now-then);
            rpc_audio_stats(&pcm);
            rpc_motion75_report(&port,&scene);
            unsigned tickets = port.scale_full+port.scale_partial+port.scale_skip;
            if (tickets) {
                printf("Scale74 hz=%u full=%u partial=%u skip=%u pixels=%llu "
                       "avg_us=%.1f max_us=%llu pcm_checks=%u\n",
                       port.scale_hz,port.scale_full,port.scale_partial,port.scale_skip,
                       port.scale_pixels,port.scale_ticks/(2.0*tickets),
                       port.scale_peak/2,port.render_polls);
                port.scale_full = port.scale_partial = port.scale_skip = port.render_polls = 0;
                port.scale_pixels = port.scale_ticks = port.scale_peak = 0;
                rpc_irq77_report(&port);
            }
            rpc_memory_interval(port.width,port.height,port.bpp);
            if (midi_pid88>0) { rpc_fluid_poll88(); rpc_fluid_report88(); }
            if (rpc_fast88 || port.ack88)
                printf("Fast88 refills=%u writes=%u multi=%u indexed_ack=%u changed=%u scans=%u rows=%u interval_ms=%.0f reserve=%u\n",
                       rpc_refill88,rpc_batch.native_vram,rpc_batch.native_stm,
                       port.ack88,port.changed88,port.scans88,port.rows88,ms,rpc_read_hits89);
            port.ack88=port.changed88=port.scans88=port.rows88=0;
            if (rpc_batch.blocks)
                printf("JIT interval builds=%u evicted=%u changed=%u guards=%u links=%u chains=%u quiet=%u watched=%u revoked=%u masked=%u\n",
                       rpc_batch.blocks-prior_blocks,rpc_batch.evictions-prior_evictions,
                       rpc_batch.modified-prior_modified,rpc_batch.guards-prior_guards,
                       rpc_batch.links-prior_links,
                       rpc_batch.chains-prior_chains,rpc_batch.quiet-prior_quiet,
                       rpc_batch.watches-watched0,rpc_batch.unwatch-revoked0,rpc_batch.masked-masked0);
#ifdef RPC_CACHE85
            if (rpc_batch.blocks)
                printf("Cache85 interval set_skip=%u page_skip=%u recycled=%u rebuilt=%u\n",
                       rpc_batch.reuse85-reuse85,rpc_batch.avoid85-avoid85,
                       rpc_batch.pool85-pool85,rpc_batch.rebuilt85-rebuilt85);
            reuse85=rpc_batch.reuse85;
            avoid85=rpc_batch.avoid85;
            pool85=rpc_batch.pool85;
            rebuilt85=rpc_batch.rebuilt85;
#endif
            if (rpc_stream_active) rpc_jit78_report(1);
            if (rpc_batch.blocks) {
                if (rpc_stream_active || rpc_batch.native_stm!=native_stm0 ||
                    rpc_stream_empty[0] || rpc_stream_empty[1] ||
                    rpc_stream_empty[2] || rpc_stream_empty[3])
                    printf("JIT STM enabled=%u native_stm=%u empty_samples_load=%u "
                           "empty_samples_store=%u empty_samples_multi=%u empty_samples_other=%u\n",
                           rpc_stream_stm,rpc_batch.native_stm-native_stm0,
                           rpc_stream_empty[0],rpc_stream_empty[1],
                           rpc_stream_empty[2],rpc_stream_empty[3]);
                memset(rpc_stream_empty,0,sizeof rpc_stream_empty);
                native_stm0=rpc_batch.native_stm;
                if (rpc_stream_active || rpc_stream_hits!=stream_hits0)
                    printf("JIT load enabled=%u rescued=%u\n",
                           rpc_stream_load,rpc_stream_hits-stream_hits0);
                stream_hits0=rpc_stream_hits;
                if (rpc_stream_active) {
                    const unsigned *x=rpc_stream_exits;
                    store_report(rpc_batch.fast_vram-fast_vram0,rpc_batch.fast_alias-fast_alias0);
                    printf("JIT pixels native_vram=%u\n",rpc_batch.native_vram-native_vram0);
                    printf("JIT stream kept=%u busy=%u direct_loads=%u samples_swi=%u "
                           "psr=%u restore=%u load=%u store=%u multi=%u other=%u missing=%u\n",
                           rpc_batch.watch_kept-kept0,rpc_batch.watch_busy-busy0,
                           rpc_batch.direct_loads-loads0,x[0],x[1],x[2],x[3],x[4],x[5],x[6],x[7]);
                }
                memset(rpc_stream_exits,0,sizeof rpc_stream_exits);
                memset(&store_stats,0,sizeof store_stats);
                fast_vram0=rpc_batch.fast_vram; fast_alias0=rpc_batch.fast_alias;
                native_vram0=rpc_batch.native_vram;
                kept0=rpc_batch.watch_kept; busy0=rpc_batch.watch_busy;
                loads0=rpc_batch.direct_loads;
                printf("JIT exits deferred=%u budget=%u cold=%u fetch=%u empty_guard=%u\n",
                       rpc_batch.deferred-defer0, rpc_batch.tails-tail0, rpc_batch.cold-cold0,
                       rpc_batch.fetch_misses-miss0, rpc_batch.empty_guards-empty0);
                defer0=rpc_batch.deferred; tail0=rpc_batch.tails; cold0=rpc_batch.cold;
                miss0=rpc_batch.fetch_misses; empty0=rpc_batch.empty_guards;
                printf("JIT handoff planned=%u SWI=%u return=%u PSR=%u\n",
                       rpc_batch.handoffs-handoff0,rpc_batch.direct_calls-calls0,
                       rpc_batch.direct_returns-returns0,rpc_batch.direct_psr-psr0);
                psr0=rpc_batch.direct_psr;
                handoff0=rpc_batch.handoffs; calls0=rpc_batch.direct_calls;
                returns0=rpc_batch.direct_returns;
            }
            printf("Guest interval FPA_traps=%u VRAM_STM=%u SWI=%u\n",
                   fpa_traps-fpa0,vram_batches-stm0,swi_entries-swi0);
            fpa0=fpa_traps; stm0=vram_batches; swi0=swi_entries;
            watched0=rpc_batch.watches;
            revoked0=rpc_batch.unwatch;
            masked0=rpc_batch.masked;
            prior_quiet=rpc_batch.quiet;
            prior_blocks=rpc_batch.blocks;
            prior_evictions=rpc_batch.evictions;
            prior_modified=rpc_batch.modified;
            prior_guards=rpc_batch.guards;
            prior_links=rpc_batch.links;
            prior_chains=rpc_batch.chains;
            printf("Live steps=%llu pc=%08x MIPS=%.2f ACK_fps=%.2f frames=%llu "
                   "Wimp Initialise=%u Poll=%u PollIdle=%u errors=%u "
                   "clock=%s T0_Hz=%.1f flyback_Hz=%.1f DDR_KiB_s=%.1f "
                   "keys=%u mouse=%u releases=%u lost=%u screen=%ux%u/%u output=%s "
                   "layout=%s leds=%u IDE=%llu/%llu/%llu "
                   "SD0_Hz=%u PCM_nonzero=%llu PCM_starved=%llu PCM_late=%u "
                   "PCM_queued=%u PCM_gaps=%u PCM_changed=%u/%u PCM_irq_late=%u burst=%.1f%% native=%.1f%% blocks=%u\n",
                   steps,current,(steps-prior_steps)/(ms*1000.0),
                   (port.acknowledgements-prior_ack)*1000.0/ms,port.acknowledgements,
                   wimp_init,wimp_poll,wimp_idle,desktop.errors,
                   rpc_realtime ? "live" : "boot", (clocks[0].expiries-prior_t0)*1000.0/ms,
                   (frame_edges-prior_edges)*1000.0/ms,(port.bytes-prior_bytes)*1000.0/(1024*ms),
                   port.keys,port.mouse,port.releases,port.lost,port.width,port.height,port.bpp,
                   !port.bpp ? "blank" : port.transport==IB_MODE && port.width==320 ? "packed" :
                   port.transport==VIDC16_MODE ? "vidc16" : port.scaled ? "scaled" : "native",
                   rpc_uk ? "UK" : "DE",rpc_key_leds(),
                   (unsigned long long)rpc_ide.reads,(unsigned long long)rpc_ide.writes,
                   (unsigned long long)rpc_ide.errors,sd0.hz,pcm.audible,pcm.stalled,pcm.late,pcm.queued,pcm.gaps,
                   pcm.changed,pcm.captured,pcm.irq_late,
                   steps == prior_steps ? 0.0 :
                       100.0*(rpc_batch.accelerated-prior_fast)/(steps-prior_steps),
                   steps == prior_steps ? 0.0 :
                       100.0*(rpc_batch.translated-prior_native)/(steps-prior_steps), rpc_batch.blocks);
            prior_native = rpc_batch.translated;
            prior_fast = rpc_batch.accelerated;
            prior_t0 = clocks[0].expiries;
            prior_edges = frame_edges;
            if (port.rgb_full) {
                printf("HDMI RGB full=%u avg_us=%.1f peak_us=%llu conversion+publication\n",
                       port.rgb_full,port.rgb_ticks/(2.0*port.rgb_full),port.rgb_peak/2);
                port.rgb_full = 0;
                port.rgb_ticks = port.rgb_peak = 0;
            }
            prior_bytes = port.bytes;
            prior_steps = steps;
            prior_ack = port.acknowledgements;
            then = now;
        }
    }
    if (probe_running==PROBE_SCENE78)
        rpc_scene78_finish(&sample,&port,hdmi_ms(),pcm.gaps,0);
    if (probe_running==PROBE_DESKTOP)
        probe_finish(hdmi_ms()-window.ms,wimp_poll+wimp_idle-window.polls,
                     port.keys+port.mouse-window.events,0);
    if (simulate) return 1;
    rpc_jit78_report(0);
    rpc_motion75_report(&port,&scene);
    if (rpc_pcm_live && !port.detached && port.status[1] == IB_ID && hdmi_core()) {
        port.status[PCM_CONTROL] = 0;
        hdmi_fence();
    }
    munmap((void *)port.pcm,4*PCM_FRAMES);
    munmap((void *)port.status,4096);
    for (int i=0;i<2;++i) munmap((void *)port.slot[i],IB_WORDS*4);
    for (int i=0;i<2;++i) {
        munmap((void *)port.vga[i],SVGA_WORDS*4);
        if (port.rgb[i]) munmap((void *)port.rgb[i],RGB_SVGA_WORDS*4);
    }
    if (midi_pid88>0 || midi_g.calls) {
        rpc_fluid_report88();
        rpc_fluid_end88();
    }
#ifdef RPC_DISPATCH89
    if (rpc_profile80)
        printf("Desktop89 profiled_entries=%u hits=%u\n",rpc_entries89,rpc_hits89);
#endif
    close(lock);
    puts(port.detached ? "Desktop detached." : "Desktop stopped. The local pattern returns automatically.");
    return 0;
}
