// SPDX-License-Identifier: GPL-2.0-only
// RiscPC desktop transport. Included after the interpreter and display helpers.
// A vblank acknowledgement lets the CPU run without blocking on the monitor.
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <unistd.h>
#include "vidc_frame.h"

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error RiscPC needs a little-endian host
#endif

enum {
    IB_BASE = 0x34000000, IB_EVEN = 0x34040000, IB_ODD = 0x34080000,
    IB_ID = 0x52504343, IB_HEADER = 16, IB_MASK = 0xffffff,
    IB_MODE = 0x42000000, IB_WORDS = (640*256/2 + 256)/4
};
struct hdmi_port {
    volatile uint32_t *status, *slot[2];
    uint32_t tick, sent, accepted;
    unsigned long long acknowledgements, heartbeat_ms, published_ms;
    unsigned bpp, valid;
    uint32_t seq, keys, mouse, releases, lost;
    unsigned long long bytes;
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
    FILE *f = fopen("/tmp/CORENAME","r");
    if (!f) return 0;
    char name[64] = {0};
    int ok = fgets(name,sizeof name,f) != NULL;
    fclose(f);
    name[strcspn(name,"\r\n")] = 0;
    return ok && !strcasecmp(name,"RiscPC");
}

static int hdmi_check_ram(FILE *f)
{
    unsigned long long low, high;
    int seen = 0;
    char line[256];
    while (fgets(line,sizeof line,f)) {
        if (!strstr(line,"System RAM")) continue;
        if (sscanf(line," %llx-%llx",&low,&high) != 2 || low >= high) return 0;
        if (low < IB_ODD + IB_WORDS*4 && high >= IB_BASE) return 0;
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

static int hdmi_open(struct hdmi_port *p)
{
    if (!hdmi_core()) fatal("Load Computer -> RiscPC v0.0.43 first (check /tmp/CORENAME)\n");
    FILE *f = fopen("/proc/iomem","r");
    if (!f || !hdmi_check_ram(f)) fatal("Cannot verify the MiSTer DDR window. No writes.\n");
    fclose(f);
    int lock = open("/tmp/icebird-live.lock",O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    if (lock < 0 || flock(lock,LOCK_EX|LOCK_NB))
        fatal("Sender lock unavailable. Stop riscpc-live or an earlier desktop first.\n");
    int fd = open("/dev/mem",O_RDWR|O_CLOEXEC|O_SYNC);
    if (fd < 0) { perror("MiSTer /dev/mem"); exit(1); }
    p->status = hdmi_map(fd,IB_BASE,4096);
    p->slot[0] = hdmi_map(fd,IB_EVEN,IB_WORDS*4);
    p->slot[1] = hdmi_map(fd,IB_ODD,IB_WORDS*4);
    close(fd);
    unsigned long long deadline = hdmi_ms()+2000;
    unsigned changes = 0, tick = p->status[0] >> 24;
    while (changes < 2 && !hdmi_stop) {
        usleep(1000);
        unsigned next = p->status[0] >> 24;
        if (p->status[1] != IB_ID) changes = 0;
        else if (tick != next) ++changes;
        tick = next;
        if (hdmi_ms() >= deadline) fatal("No RPC43 heartbeat. Check RiscPC.rbf version.\n");
    }
    if (!hdmi_stop) puts("RPC43 heartbeat OK. Source -> Auto. Ctrl+C stops the desktop.");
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

// The FPGA commits one 64-bit {sequence, event} before publishing its head.
// Sequence differences are modulo 2^32. The guest never sees stale events
// from boot, a previous sender, an overwritten slot or the OSD.
enum { RPC_HEAD = 32, RPC_RING = 256, RPC_MASK = 127, RPC_ID = 0x52504349 };

static void rpc_drain(struct hdmi_port *p)
{
    volatile uint32_t *s = p->status;
    if (s[RPC_HEAD+1] != RPC_ID) fatal("Input channel offline. Check RiscPC.rbf\n");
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

// Each DDR slot has a different history. Always publish the ticket, but
// write only changed 256-byte blocks. No reads from uncached pixel memory.
static void hdmi_copy(struct hdmi_port *p, unsigned bank, const uint32_t *src)
{
    enum { BLOCK = 64 };
    _Static_assert(IB_WORDS % BLOCK == 0, "Whole DDR blocks required");
    static uint32_t shadow[2][IB_WORDS];
    uint32_t *old = shadow[bank];
    volatile uint32_t *out = p->slot[bank];
    for (unsigned i = 0; i < IB_WORDS; i += BLOCK) {
        if ((p->valid & (1u << bank)) && !memcmp(old+i,src+i,BLOCK*4)) continue;
        memcpy(old+i,src+i,BLOCK*4);
        for (unsigned j = i; j < i+BLOCK; ++j) out[j] = src[j];
        p->bytes += BLOCK*4;
    }
    p->valid |= 1u << bank;
}

static void hdmi_selftest(void)
{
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
    puts("PASS: USB keys, PS/2 IRQ, three mouse buttons, OSD release, ring wrap and overrun");
    hdmi_copy(&p,0,frame);
    hdmi_copy(&p,1,frame);
    hdmi_copy(&p,0,frame);
    frame[IB_WORDS-1] = 0x123456;
    hdmi_copy(&p,0,frame);
    if (p.bytes != 8*IB_WORDS + 256 || buffers[1][IB_WORDS-1] ||
        memcmp(frame,buffers[0],sizeof frame)) fatal("DDR shadow failed\n");
    puts("PASS: both DDR banks, unchanged frame and partial update");
}

// Only present between interpreter batches. A stalled or absent display must
// never change the emulated timers, inject an IRQ or consume guest memory.
static void hdmi_update(struct hdmi_port *p, unsigned long long now, int simulate)
{
    uint32_t status = p->status[0], tick = status >> 24;
    if (p->status[1] != IB_ID) fatal("RPC43 signature lost. Stopping.\n");
    if (p->sent && p->sent != p->accepted) {
        if ((status & IB_MASK) == p->sent) {
            p->accepted = p->sent;
            if (!p->acknowledgements++)
                printf("FPGA ACK=%06x steps=%llu\n", p->sent,steps);
        } else if (now - p->published_ms > 1000)
            fatal("No FPGA ACK for ticket %06x\n",p->sent);
    }
    if (tick == p->tick) {
        if (now - p->heartbeat_ms > 1000) fatal("FPGA heartbeat stopped\n");
        return;
    }
    p->tick = tick;
    p->heartbeat_ms = now;
    if (!simulate && !hdmi_core()) fatal("Core changed. Stopping.\n");
    if (p->sent != p->accepted) return;
    static uint32_t frame[IB_WORDS];
    unsigned bpp = vidc_frame(frame);
    if (bpp != p->bpp) {
        if (bpp) printf("HDMI VIDC20 640x256 %ubpp steps=%llu\n",bpp,steps);
        else puts("HDMI waiting for a linear 640x256 indexed VIDC20 screen");
        p->bpp = bpp;
    }
    if (!bpp || hdmi_stop) return;
    // Avoid reusing a stale publication or ACK on restart and at wrap.
    unsigned ticket = p->status[IB_HEADER] & IB_MASK;
    do { ticket = ticket == IB_MASK ? 1 : ticket + 1; }
    while (ticket == (status & IB_MASK));
    hdmi_copy(p,ticket & 1,frame);
    hdmi_fence();
    p->status[IB_HEADER] = IB_MODE | ticket;
    hdmi_fence();
    p->sent = ticket;
    p->published_ms = now;
}

static int hdmi_run(int simulate)
{
    struct hdmi_port port = {0};
    static uint32_t mailbox[IB_HEADER+1], buffers[2][IB_WORDS];
    int lock = -1;
    signal(SIGINT,hdmi_interrupt);
    signal(SIGTERM,hdmi_interrupt);
    if (simulate) {
        // The synthetic guest exercises the same publication path in QEMU.
        // No physical mappings, input devices, ROMs or snapshots are needed.
        port.status = mailbox;
        port.slot[0] = buffers[0];
        port.slot[1] = buffers[1];
        mailbox[1] = IB_ID;
        mailbox[IB_HEADER] = IB_MODE | IB_MASK;
    } else lock = hdmi_open(&port);

    unsigned long long then = simulate ? 0 : hdmi_ms();
    unsigned long long prior_steps = 0, prior_ack = 0;
    port.heartbeat_ms = then;
    port.tick = port.status[0] >> 24;
    unsigned batch = 0, prior_t0 = 0, prior_edges = 0;
    unsigned long long prior_bytes = 0, next_io = 0;
    rpc_input_reset();
    while (!hdmi_stop) {
        if (arm_exec() != 200) stop("early return",current);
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
            unsigned long long tick = rpc_now();
            if (rpc_realtime) {
                rpc_sync(tick);
            } else if ((wimp_poll || wimp_idle) &&
                       (!desktop.started || desktop.consumed == DESKTOP_BYTES ||
                        desktop.cancelled)) {
                // Preserve boot-time polling and the proven CLI sequence.
                // Discard input queued before the Wimp acquired focus.
                rpc_last_tick = tick;
                port.seq = port.status[RPC_HEAD];
                rpc_realtime = 1;
                puts("Wimp ready. Desktop clock and MiSTer input active.");
            }
            if (tick < next_io) continue;
            next_io = tick + 2000; // poll the link every 1 ms
            now = tick/2000;
            if (rpc_realtime) rpc_drain(&port);
        }
        hdmi_update(&port,now,simulate);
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
            printf("Live steps=%llu pc=%08x MIPS=%.2f ACK_fps=%.2f frames=%llu "
                   "Wimp Initialise=%u Poll=%u PollIdle=%u errors=%u "
                   "clock=%s T0_Hz=%.1f flyback_Hz=%.1f DDR_KiB_s=%.1f "
                   "keys=%u mouse=%u releases=%u lost=%u\n",
                   steps,current,(steps-prior_steps)/(ms*1000.0),
                   (port.acknowledgements-prior_ack)*1000.0/ms,port.acknowledgements,
                   wimp_init,wimp_poll,wimp_idle,desktop.errors,
                   rpc_realtime ? "live" : "boot", (clocks[0].expiries-prior_t0)*1000.0/ms,
                   (frame_edges-prior_edges)*1000.0/ms,(port.bytes-prior_bytes)*1000.0/(1024*ms),
                   port.keys,port.mouse,port.releases,port.lost);
            prior_t0 = clocks[0].expiries;
            prior_edges = frame_edges;
            prior_bytes = port.bytes;
            prior_steps = steps;
            prior_ack = port.acknowledgements;
            then = now;
        }
    }
    if (simulate) return 1;
    munmap((void *)port.status,4096);
    for (int i=0;i<2;++i) munmap((void *)port.slot[i],IB_WORDS*4);
    close(lock);
    puts("Desktop stopped. The local pattern returns automatically.");
    return 0;
}
