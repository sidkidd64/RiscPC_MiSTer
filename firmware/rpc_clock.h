// SPDX-License-Identifier: GPL-2.0-only
// Desktop time is independent of CPU throughput and FPGA presentation.
// Absolute 500 ns timestamps retain fractional ticks across host batches.
static unsigned long long rpc_last_tick;

static unsigned long long rpc_now(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) fatal("No monotonic clock\n");
    return (unsigned long long)t.tv_sec * 2000000 + t.tv_nsec / 500;
}

// Missed edges count, but an IOMD source has just one pending IRQ bit.
// Advance even after a host scheduling delay without a per-tick loop.
static void rpc_advance(unsigned long long ticks)
{
    if (!ticks) return;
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

    // Mode 0 at 50 Hz. IOCR is high for the first 1 ms of each field.
    unsigned long long phase = frame_ticks + ticks;
    if (phase >= 40000) {
        unsigned edges = phase / 40000;
        frame_edges += edges;
        phase %= 40000;
        if (video_ctrl & 0x20) {
            cursor.addr = cursor.init;
            cursor.reloads += edges;
        }
        irq |= IOMD_IRQA_FLYBACK;
        flyback = 1;
    }
    frame_ticks = phase;
    if (phase >= 2000) flyback = 0;
    if (irq) {
        bank_a.status |= irq;
        sync_lines();
    }
}

static void rpc_sync(unsigned long long now)
{
    rpc_advance(now - rpc_last_tick);
    rpc_last_tick = now;
}

static void rpc_clock_selftest(void)
{
    clocks[0] = (struct countdown){0x4e1f,0x4e1f,0,0};
    clocks[1] = (struct countdown){0xffff,0xffff,0,0};
    frame_edges = frame_ticks = flyback = 0;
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
    bank_a.mask = 0;
    sync_lines();
    puts("PASS: IOMD 2 MHz, T0 100 Hz, 50 Hz flyback, IRQ latch and delayed batches");
}
