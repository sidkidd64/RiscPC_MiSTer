// SPDX-License-Identifier: GPL-2.0-only
// Desktop time is independent of CPU throughput and FPGA presentation.
// Absolute 500 ns timestamps retain fractional ticks across host batches.
static unsigned long long rpc_last_tick;
// One field is 200000 units, so a 500 ns tick advances by exactly 5 or 6.
// The first live batch inherits the 50 Hz phase of the boot-time clock.
static unsigned rpc_field_phase = UINT32_MAX;

// The static armhf libc can fall back from clock_gettime64 to
// clock_gettime on every read on older kernels. Probe the native 32-bit
// monotonic ABI once, before the live session. It competes against libc
// (including its vDSO when available) at the same resolution and cadence.
// On other platforms, timekeeping always goes through libc.
#if defined(__arm__) && defined(__linux__)
#include <sys/syscall.h>
#include <unistd.h>
#if defined(__ARM_EABI__) && defined(SYS_clock_gettime) && SYS_clock_gettime == 263
#define RPC_ARM_MONOTONIC 1
#endif
#endif

static inline uint64_t rpc_tick32(uint32_t sec,uint32_t ns)
{
    return (uint64_t)sec*2000000u + ns/500u;
}

static inline uint64_t rpc_libc_tick(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) fatal("No monotonic clock\n");
    // A32 can multiply two 32-bit factors directly into a 64-bit result.
    if (__builtin_expect((uint64_t)t.tv_sec<=UINT32_MAX,1))
        return rpc_tick32((uint32_t)t.tv_sec,(uint32_t)t.tv_nsec);
    return (uint64_t)t.tv_sec*2000000u + (uint32_t)t.tv_nsec/500u;
}

#ifdef RPC_ARM_MONOTONIC
static int rpc_direct_clock;

static inline uint64_t rpc_arm_tick(void)
{
    // Use the syscall's own layout, independent of libc's time_t.
    struct { int32_t sec; uint32_t ns; } t;
#if defined(__GNUC__) && !defined(__thumb__)
    // Linux ARM EABI. Supply only the two actual arguments, skipping
    // syscall()'s variadic register shuffle and errno translation. r7
    // may be a frame pointer in Thumb builds, which keep the wrapper.
    register long status __asm__("r0")=CLOCK_MONOTONIC;
    register void *buf __asm__("r1")=&t;
    register long nr __asm__("r7")=SYS_clock_gettime;
    __asm__ volatile("svc #0" : "+r"(status), "=m"(t)
                     : "r"(buf), "r"(nr) : "cc", "memory");
#else
    long status=syscall(SYS_clock_gettime,CLOCK_MONOTONIC,&t);
#endif
    if (status || t.sec<0 || t.ns>=1000000000u) return UINT64_MAX;
    return rpc_tick32((uint32_t)t.sec,t.ns);
}
#endif

static unsigned long long rpc_now(void)
{
#ifdef RPC_ARM_MONOTONIC
    if (rpc_direct_clock) {
        uint64_t tick=rpc_arm_tick();
        if (__builtin_expect(tick!=UINT64_MAX,1)) return tick;
        // A failed read or a 32-bit uptime overflow cannot move the
        // timer backwards. Return to libc for this and all later reads.
        rpc_direct_clock=0;
    }
#endif
    return rpc_libc_tick();
}

// Keep the total of 6,144 timed reads. Shorter pairs reduce sensitivity
// to isolated preemptions. Compare medians in ticks before rounding to ns.
enum { RPC_CLOCK_PAIRS=12, RPC_CLOCK_READS=256 };
struct rpc_clock_trial {
    uint32_t ticks[2][RPC_CLOCK_PAIRS];
    uint64_t ns[2];
    unsigned wins;
};

static inline int rpc_clock_choose(struct rpc_clock_trial *trial)
{
    trial->wins=0;
    for (unsigned i=0;i<RPC_CLOCK_PAIRS;++i)
        trial->wins+=trial->ticks[1][i]<trial->ticks[0][i];
    uint64_t middle[2];
    for (unsigned k=0;k<2;k++) {
        uint32_t *v=trial->ticks[k];
        for (unsigned i=1;i<RPC_CLOCK_PAIRS;++i) {
            uint32_t t=v[i];
            unsigned j=i;
            while (j && v[j-1]>t) { v[j]=v[j-1]; --j; }
            v[j]=t;
        }
        // Twice the median, so half ticks are retained in the decision.
        middle[k]=(uint64_t)v[RPC_CLOCK_PAIRS/2-1]+v[RPC_CLOCK_PAIRS/2];
        trial->ns[k]=(middle[k]*250+RPC_CLOCK_READS/2)/RPC_CLOCK_READS;
    }
    return trial->wins>=8 && middle[1] && middle[1]*20<=middle[0]*19;
}

#ifdef RPC_ARM_MONOTONIC
// Bracket each batch with the existing reference. Disqualify the direct
// path on any failed read, backwards step or inconsistent clock domain.
static uint32_t rpc_clock_cost(int direct)
{
    uint64_t start=rpc_libc_tick(), last=start;
    for (unsigned i=0;i<RPC_CLOCK_READS;++i) {
        uint64_t t=direct ? rpc_arm_tick() : rpc_libc_tick();
        if (t==UINT64_MAX || t<last) return 0;
        last=t;
    }
    uint64_t end=rpc_libc_tick();
    if (end<last || end-start>UINT32_MAX) return 0;
    return (uint32_t)(end-start);
}
#endif

static void rpc_clock_select(void)
{
#ifdef RPC_ARM_MONOTONIC
    rpc_direct_clock=0;
    const char *opt=getenv("RISCPC_CLOCK");
    if (opt && !strcmp(opt,"libc")) {
        puts("Host clock MONOTONIC path=libc forced=1");
        return;
    }
    struct rpc_clock_trial trial;
    for (unsigned round=0;round<RPC_CLOCK_PAIRS;++round) {
        for (unsigned i=0;i<2;++i) {
            unsigned k=(round&1)^i;
            trial.ticks[k][round]=rpc_clock_cost(k);
            if (!trial.ticks[k][round]) {
                puts("Host clock MONOTONIC path=libc direct=unavailable");
                return;
            }
        }
    }
    rpc_direct_clock=rpc_clock_choose(&trial);
    printf("Host clock MONOTONIC path=%s libc_ns=%llu arm_ns=%llu wins=%u/%u stat=median\n",
           rpc_direct_clock ? "arm" : "libc",(unsigned long long)trial.ns[0],
           (unsigned long long)trial.ns[1],trial.wins,RPC_CLOCK_PAIRS);
#endif
}

// Missed edges count, but an IOMD source has just one pending IRQ bit.
// Advance even after a host scheduling delay without a per-tick loop.
static __attribute__((noinline)) void rpc_edges(uint64_t ticks,unsigned rate)
{
    unsigned irq = 0;
    for (unsigned i = 0; i < 2; ++i) {
        struct countdown *t = &clocks[i];
        if (ticks <= t->count) {
            t->count -= (unsigned)ticks;
        } else {
            unsigned period = 1u + t->reload;
            unsigned long long rest = ticks - (t->count + 1u);
            t->count = t->reload - rest % period;
            t->expiries += 1 + rest / period;
            irq |= i ? IOMD_IRQA_TIMER_1 : IOMD_IRQA_TIMER_0;
        }
    }

    // Keep fractional phase across 50/60 Hz mode changes and host delays.
    // Track the actual ticks since an edge separately for the 1 ms IOCR pulse.
    unsigned long long phase = rpc_field_phase + ticks * rate;
    if (phase >= 200000) {
        unsigned edges = phase / 200000;
        frame_edges += edges;
        phase %= 200000;
        frame_ticks = (unsigned)phase / rate;
        if (video_ctrl & 0x20) {
            cursor.addr = cursor.init;
            cursor.reloads += edges;
        }
        irq |= IOMD_IRQA_FLYBACK;
        flyback = 1;
    } else frame_ticks += (unsigned)ticks;
    rpc_field_phase = (unsigned)phase;
    if (frame_ticks >= 2000) flyback = 0;
    if (irq) {
        bank_a.status |= irq;
        sync_lines();
    }
}

static int rpc_legacy_flyback74;

static inline unsigned rpc_flyback_hz(void)
{
    if (!(video_ctrl & 0x20) || display.bounds != 15) return 50;
    unsigned width = (display.raw[0x84] & 0x3ffe) - (display.raw[0x83] & 0x3ffe);
    unsigned height = (display.raw[0x94] & 0x1fff) - (display.raw[0x93] & 0x1fff);
    if ((width == 640 && height == 480) || (width == 800 && height == 600)) return 60;

    // The captured 320x480/16 timing has the same SYNTH, VCR and
    // clocks per line as 640x480/8 VGA. (HCR + 8) * (CTRL[4:2] + 1)
    // is 400 * 8 vs 800 * 4. Leave other narrow modes at the old rate.
    if (width == 320 && height == 480 && !rpc_legacy_flyback74 &&
        display.raw[0xe0] == 0xe000149c && display.raw[0x80] == 0x80000188 &&
        display.raw[0x90] == 0x9000020b && display.raw[0xd0] == 0xd0001404)
        return 60;
    return 50;
}

static void rpc_advance(unsigned long long ticks)
{
    if (!ticks) return;
    if (fdc.index_ticks) fdc_index87(ticks);
    unsigned rate = rpc_flyback_hz() / 10;
    if (rpc_field_phase == UINT32_MAX) rpc_field_phase = frame_ticks * 5;
    // Most 200-step slices cover only a few dozen 500 ns ticks. If
    // neither counter expires and no field wraps, no divide is needed.
    // The counters are 16 bits, so the bounded phase sum fits in 32.
    if (ticks<=clocks[0].count && ticks<=clocks[1].count) {
        unsigned delta=(unsigned)ticks, phase=rpc_field_phase+delta*rate;
        if (phase<200000) {
            clocks[0].count-=delta;
            clocks[1].count-=delta;
            rpc_field_phase=phase;
            frame_ticks+=delta;
            if (frame_ticks>=2000) flyback=0;
            return;
        }
    }
    rpc_edges(ticks,rate);
}

static void rpc_sync(unsigned long long now)
{
    rpc_advance(now - rpc_last_tick);
    rpc_last_tick = now;
}

// Group only host polls between full arm_exec calls. The guest still
// runs every instruction, including the 100-step device boundaries.
// A skipped poll NEVER advances emulated time by an estimate.
#define RPC_CADENCE75 1
enum { RPC_CADENCE_MAX=7 };
struct rpc_cadence_stats {
    unsigned groups[RPC_CADENCE_MAX],catchups,slow,early_pcm;
    uint64_t peak,group_peak;
};
static struct {
    unsigned enabled,legacy,remaining,skipped,io,idle_pcm,quiet75;
    uint64_t last;
    struct rpc_cadence_stats stats;
} cadence;

// An IOMD status/ack or VIDC timing change may be the first visible
// operation after a deferred check. Settle the old state up to a true
// timestamp first. Timer writes have their own immediate sync in timer_io.
static inline void rpc_clock_barrier(int timer_write)
{
    if (cadence.skipped && !cadence.io && !timer_write) {
        rpc_sync(rpc_now());
        ++cadence.stats.catchups;
    }
    cadence.io=1;
}

static void rpc_clock_selftest(void)
{
    clocks[0] = (struct countdown){0x4e1f,0x4e1f,0,0};
    clocks[1] = (struct countdown){0xffff,0xffff,0,0};
    frame_edges = frame_ticks = flyback = 0;
    rpc_field_phase = UINT32_MAX;
    display.bounds = 15;
    display.raw[0x83] = 128; display.raw[0x84] = 768;
    display.raw[0x93] = 33; display.raw[0x94] = 289;
    bank_a.mask = IOMD_IRQA_TIMER_0 | IOMD_IRQA_FLYBACK;
    bank_a.status = 0;
    cursor.reloads = 0;
    cursor.init = RAM + 0x3800;
    video_ctrl = 0x20;
    rpc_advance(19999);
    if (clocks[0].count || clocks[0].expiries || flyback || bank_a.status)
        fatal("Early timer expiry\n");
    rpc_advance(1);
    if (clocks[0].count != 19999 || bank_a.status != IOMD_IRQA_TIMER_0 ||
        !(arm.event & 1)) fatal("T0 IRQ failed\n");
    rpc_advance(20000);
    if (!flyback || !(bank_a.status & IOMD_IRQA_FLYBACK)) fatal("No flyback\n");
    rpc_advance(1999);
    if (!flyback) fatal("Short flyback\n");
    rpc_advance(1);
    if (flyback || !(bank_a.status & IOMD_IRQA_FLYBACK)) fatal("Flyback latch failed\n");
    rpc_advance(2000000 - 42000);
    if (clocks[0].expiries != 100 || clocks[0].count != 19999 ||
        clocks[1].expiries != 30 || clocks[1].count != 31615 ||
        frame_edges != 50 || frame_ticks || !flyback || cursor.reloads != 50 ||
        cursor.addr != cursor.init) fatal("Desktop clock drift\n");

    // Mode 28 has three uneven fields in 100000 ticks. Test the first
    // fractional transition, then let a single late batch span 57 more.
    display.raw[0x94] = 513;
    rpc_advance(33333);
    if (frame_edges != 50 || flyback) fatal("Early VGA flyback\n");
    rpc_advance(1);
    if (frame_edges != 51 || !flyback || frame_ticks) fatal("VGA flyback missing\n");
    rpc_advance(1999);
    if (!flyback) fatal("Short VGA flyback\n");
    rpc_advance(1);
    if (flyback) fatal("Long VGA flyback\n");
    rpc_advance(100000 - 35334);
    if (frame_edges != 53 || rpc_field_phase || frame_ticks) fatal("VGA phase drift\n");
    rpc_advance(1900000);
    if (frame_edges != 110 || frame_ticks || rpc_field_phase || !flyback ||
        cursor.reloads != 110 || clocks[0].expiries != 200) fatal("VGA clock drift\n");

    // Simulate handoff from a partly elapsed diagnostic field. Half a
    // legacy field leaves half a VGA field, with no extra edge at handoff.
    frame_ticks = 20000;
    flyback = 0;
    rpc_field_phase = UINT32_MAX;
    rpc_advance(16666);
    if (frame_edges != 110 || flyback) fatal("Boot phase lost\n");
    rpc_advance(1);
    if (frame_edges != 111 || !flyback) fatal("VGA handoff failed\n");
    rpc_advance(1500);
    display.raw[0x94] = 289;
    rpc_advance(499);
    if (!flyback) fatal("Truncated flyback on mode change\n");
    rpc_advance(1);
    if (flyback) fatal("Extended flyback on mode change\n");
    rpc_advance(2000000);
    if (frame_edges != 161) fatal("Legacy timing did not resume\n");
    bank_a.mask = 0;
    sync_lines();
    puts("PASS: IOMD 2 MHz, T0 100 Hz, 50/60 Hz flyback, boot phase, IRQ latch and delayed batches");
}
