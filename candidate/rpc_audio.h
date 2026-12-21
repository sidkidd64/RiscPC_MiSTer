// SPDX-License-Identifier: GPL-2.0-only
// Hardware desktop only. Feed the FPGA 64 stereo frames per DDR burst.
// RISC OS SoundDMA (PRM chapter 132) stores signed left in bits 31..16
// and right in bits 15..0. Do not send legacy logarithmic VIDC bytes.
enum {
    PCM_BASE = 0x34010000, PCM_FRAMES = 4096,
    PCM_RATE = 48000, PCM_CONTROL = IB_HEADER + 1,
    PCM_FIFO = 16384, PCM_BOOT = PCM_RATE*320/1000, PCM_LIVE = PCM_RATE*40/1000,
    PCM_DEBT = PCM_RATE*32/1000, PCM_FADE = PCM_RATE/1000
};
_Static_assert(!(PCM_FIFO & (PCM_FIFO-1)) && PCM_FIFO >= PCM_BOOT + PCM_RATE/50,
               "PCM FIFO must have a power-of-two size and room to catch up");
_Static_assert(PCM_DEBT < PCM_LIVE && PCM_RATE/50 < 1024,
               "Keep recovery within the live prebuffer and FPGA prefill");
struct rpc_audio {
    volatile uint32_t *ring, *control;
    unsigned long long tick, audible, stalled;
    uint32_t epoch, previous, written, published;
    unsigned carry, phase, delay, source, remaining, serial, hz, late;
    // SD0 offsets cannot cross a 4 KiB page. No guest pointers survive
    // the snapshot, even if a large bank takes many ticks to play.
    uint32_t bank[1024];
    unsigned generation, hold, credit, changed, captured, irq_late;
    unsigned sfr, scr, reported;
    unsigned long long armed;
    uint32_t fifo[PCM_FIFO];
    unsigned take, queued, debt, playing, gaps, nonzero;
    unsigned long long last_input;
    uint32_t last_pcm;
    unsigned fade_out, fade_in;
    unsigned long long tick_max, dropped, prior_stalled, prior_audible;
    unsigned prior_gaps, prior_swaps, debt_max;
    unsigned metered, peak[2], crossings[2];
    int last[2];
};

static void rpc_audio_publish(struct rpc_audio *a)
{
    // One uncached 32-bit store commits a complete block count and the
    // guest LED mask. Its neighbour is the independent video ticket.
    uint32_t v = 0xa5000000u | (rpc_key_leds() << 21) |
                 a->epoch | ((a->written >> 6) & 0xffff);
    if (v == a->published) return;
    hdmi_fence();
    *a->control = a->published = v;
}

static void rpc_audio_start(struct rpc_audio *a, volatile uint32_t *ring,
                            volatile uint32_t *s, unsigned long long tick)
{
    *a = (struct rpc_audio){
        .ring = ring, .control = s + PCM_CONTROL, .tick = tick,
        .epoch = (s[PCM_CONTROL] + 0x10000u) & 0x1f0000u,
        .delay = PCM_RATE / 20
    };
    rpc_audio_publish(a);
}

static uint32_t rpc_blend(uint32_t x, uint32_t y, unsigned phase)
{
    int w = (int)(phase * 32768u / PCM_RATE);
    int l = (int16_t)(x >> 16) * (32768-w) + (int16_t)(y >> 16) * w;
    int r = (int16_t)x * (32768-w) + (int16_t)y * w;
    return ((uint32_t)(l >> 15) << 16) | (uint16_t)(r >> 15);
}

// RISC OS SoundDMA programs the descriptor before filling the RAM. For
// legacy voices it also expands mu-law bytes to linear stereo in place.
// Never play the transient buffer from the middle of that conversion.
// Let the source clock advance until the transfer deadline (up to 10 ms
// for longer banks), then consume one coherent copy. Credit represents
// elapsed output frames, so this wait does not slow down the DMA clock.
static void rpc_audio_arm(struct rpc_audio *a)
{
    unsigned slot = (sd0.status & IOMD_DMA_STATUS_BUFFER) * 2;
    uint32_t page = sd0.addr[slot] & 0xfffff000u;
    unsigned start = sd0.addr[slot] & 0xff0;
    unsigned end = (sd0.addr[slot+1] & 0xff0) + 16;
    unsigned n = end > start ? (end - start)/4 : 0;
    a->hz = sd0.hz;
    a->serial = (display.raw[0xb1] & 2) != 0;
    a->source = ((page - RAM) + start) / 4;
    a->remaining = n;
    if (n && page - RAM < 128*MIB) {
        sd0.frames += n;
    } else {
        ++sd0.skipped;
        a->serial = 0;
        a->remaining = 64;
    }
    if (!a->serial) {
        a->previous = 0;
        return;
    }
    a->armed = a->tick;
    a->sfr = display.raw[0xb0] & 255;
    a->scr = display.raw[0xb1] & 255;
    unsigned period = (n*PCM_RATE - a->phase + a->hz-1)/a->hz;
    a->hold = period < PCM_RATE/100 ? period : PCM_RATE/100;
    // Compare with the final bank before allowing any samples through.
    memcpy(a->bank,main_ram+a->source,n*sizeof(uint32_t));
}

static int rpc_audio_ready(struct rpc_audio *a, unsigned *due)
{
    if (!a->remaining) {
        unsigned b = sd0.status & IOMD_DMA_STATUS_BUFFER;
        if ((sd0.status & IOMD_DMA_STATUS_INTERRUPT) || (sd0.programming & (1u<<b)))
            return 0;
        rpc_audio_arm(a);
    }
    if (!a->hold) return 1;
    unsigned add = a->hold - a->credit;
    if (add > *due) add = *due;
    a->credit += add;
    *due -= add;
    if (a->credit < a->hold) return 0;
    // Even a full bank of catch-up time can coincide with a guest IRQ.
    // Wait for in-place conversion before copying the bank. Allow
    // one live prebuffer for a busy mixer. Keep the boot limit intact.
    if ((arm.mode & 15) == IRQ) {
        if (a->tick - a->armed < (rpc_realtime ? 80000u : 40000u)) return 0;
        ++a->irq_late;
    }
    size_t bytes = a->remaining*sizeof(uint32_t);
    const uint32_t *p = main_ram+a->source;
    ++a->captured;
    if (memcmp(a->bank,p,bytes)) {
        ++a->changed;
        memcpy(a->bank,p,bytes);
    }
    a->source = 0;
    a->hold = 0;
    return 1;
}

static uint32_t rpc_audio_sample(struct rpc_audio *a)
{
    uint32_t in = a->serial ? a->bank[a->source] : 0;
    uint32_t out = a->previous || in ? rpc_blend(a->previous, in, a->phase) : 0;
    a->phase += a->hz;
    while (a->phase >= PCM_RATE) {
        a->phase -= PCM_RATE;
        a->previous = a->serial ? a->bank[a->source] : 0;
        ++a->source;
        if (!--a->remaining) {
            // Complete the same A/B handoff as the diagnostic model.
            sd0.status |= IOMD_DMA_STATUS_INTERRUPT | IOMD_DMA_STATUS_OVERRUN;
            sd0.status ^= IOMD_DMA_STATUS_BUFFER;
            bank_dma.status |= IOMD_IRQDMA_SOUND_0;
            ++sd0.swaps;
            sync_lines();
            a->phase %= PCM_RATE;
            break;
        }
    }
    return out;
}

// Measure the first 100 ms of the actual outgoing stream, beginning with
// the first non-silent frame. Useful to distinguish noisy source data from
// a discontinuity between DMA blocks. No sample data is logged.
static void rpc_audio_meter(struct rpc_audio *a, uint32_t v)
{
    if (!v && !a->metered) return;
    for (unsigned i = 0; i < 2; ++i) {
        int n = (int16_t)(v >> (i ? 0 : 16));
        unsigned level = n < 0 ? -n : n;
        if (level > a->peak[i]) a->peak[i] = level;
        if (n && a->last[i] && (a->last[i] < 0) != (n < 0)) ++a->crossings[i];
        if (n) a->last[i] = n;
    }
    if (++a->metered == PCM_RATE/10 && rpc_pcm_live)
        printf("SD0 first 100ms L/R peak=%u/%u crossings=%u/%u gaps=%u "
               "changed=%u/%u irq_late=%u\n",
               a->peak[0],a->peak[1],a->crossings[0],a->crossings[1],a->gaps,
               a->changed,a->captured,a->irq_late);
}

static void rpc_audio_tick(struct rpc_audio *a, unsigned long long tick)
{
    unsigned long long dt = tick - a->tick;
    if (dt < 250) return;
    a->tick = tick;
    // At 2 MHz each group of 125 ticks produces exactly three frames.
    // A redraw can take longer than 10 ms. Refill up to 20 ms live
    // (960 frames, below the FPGA prefill) or 10 ms during !Boot.
    // Charge any longer stall to the host, separate from guest IRQs.
    if (dt > a->tick_max) a->tick_max = dt;
    unsigned cap = rpc_realtime ? 40000 : 20000;
    if (dt > 20000) ++a->late;
    if (dt > cap) {
        unsigned long long excess = (dt-cap)*3 + a->carry;
        a->dropped += excess/125;
        a->carry = excess%125;
        dt = cap;
    }
    unsigned units = (unsigned)dt * 3 + a->carry;
    unsigned frames = units / 125;
    a->carry = units % 125;

    // The guest can mask IRQs for longer than a sound bank during !Boot.
    // Keep a single pending completion. Match the old 2 ms IRQ catch-up
    // limit during boot. Once live, absorb up to 32 ms of debt within
    // the 40 ms prebuffer. Repay gradually (at most twice real time)
    // so the guest driver can keep up.
    // Missing source time must not inject zeroes *between* DMA banks.
    int active = sd0.initialized && (sd0.control & 0x20);
    if (!active || a->generation != sd0.generation) {
        a->generation = sd0.generation;
        a->hold = a->credit = a->debt = 0;
        a->remaining = a->previous = a->phase = 0;
    }
    if (active) {
        unsigned due = frames + a->debt;
        unsigned n = rpc_realtime && due > 2*frames ? 2*frames : due;
        unsigned deferred = due - n;
        while ((n || a->credit) && a->queued < PCM_FIFO) {
            if (a->delay) { --a->delay; --n; continue; }
            if (!rpc_audio_ready(a,&n)) break;
            if (a->credit) --a->credit;
            else --n;
            uint32_t v = rpc_audio_sample(a);
            if (v && !a->reported && rpc_pcm_live) {
                a->reported = 1;
                printf("SD0 first signal SCR=%02x SFR=%02x serial16=%u source_Hz=%u output_Hz=%u\n",
                       a->scr,a->sfr,a->serial,a->hz,PCM_RATE);
            }
            // Do not fill the prebuffer with idle silence before a note.
            if (!v && !a->queued && !a->playing) continue;
            a->fifo[(a->take+a->queued++) & (PCM_FIFO-1)] = v;
            a->nonzero += v != 0;
            a->last_input = tick;
        }
        unsigned limit = rpc_realtime ? PCM_DEBT : PCM_RATE/500;
        unsigned pending = n + deferred;
        a->debt = pending < limit ? pending : limit;
        if (a->debt > a->debt_max) a->debt_max = a->debt;
        a->stalled += pending - a->debt;
    }

    // Stage 320 ms of guest PCM during startup, enough for a short chime
    // even if the CPU is late on every refill. The desktop uses 40 ms.
    // Flush finite sounds on disable or if no new bank arrives for 1 s.
    int flush = !active || tick - a->last_input >= 2000000;
    if (a->queued && (flush || a->queued >= (rpc_realtime ? PCM_LIVE : PCM_BOOT)))
        a->playing = 1;

    // The FPGA always receives a paced 48 kHz stream. Keep separate
    // counters for missed source deadlines and actual FIFO underruns.
    for (unsigned n = 0; n < frames; ++n) {
        uint32_t v = 0;
        if (a->playing) {
            if (a->queued) {
                v = a->fifo[a->take++ & (PCM_FIFO-1)];
                --a->queued;
                if (v) --a->nonzero;
                if (a->fade_in) {
                    a->fade_out = 0;
                    v = rpc_blend(0,v,(PCM_FADE - --a->fade_in)*(PCM_RATE/PCM_FADE));
                }
                a->last_pcm = v;
            } else {
                if (!flush) {
                    ++a->gaps;
                    // Down/up ramps soften the two discontinuities of a
                    // genuine underrun. Never stretch an on-time stream.
                    if (rpc_realtime) a->fade_out = a->fade_in = PCM_FADE;
                }
                a->playing = 0;
            }
        }
        if (a->fade_out)
            v = rpc_blend(0,a->last_pcm,--a->fade_out*(PCM_RATE/PCM_FADE));
        a->audible += v != 0;
        if (a->metered < PCM_RATE/10) rpc_audio_meter(a,v);
        a->ring[a->written++ & (PCM_FRAMES-1)] = v;
    }
    // Once only trailing silence remains there is no reason to carry
    // startup latency into later sounds. An exactly empty FIFO can still
    // be refilled on the next call without any gap in the output.
    if (!a->nonzero && a->queued) a->playing = a->queued = 0;
    rpc_audio_publish(a);
}

// Interval counters for demo playback. Always reset after the Live
// sample so the idle desktop does not inherit startup peaks.
static void rpc_audio_stats(struct rpc_audio *a)
{
    if (rpc_realtime && (a->audible != a->prior_audible ||
                         a->gaps != a->prior_gaps || a->dropped))
        printf("SD0 interval serial16=%u banks=%u signal=%llu missed=%llu "
               "gaps=%u host_drop=%llu tick_max_us=%llu debt_peak=%u\n",
               !!(display.raw[0xb1] & 2),sd0.swaps-a->prior_swaps,
               a->audible-a->prior_audible,a->stalled-a->prior_stalled,
               a->gaps-a->prior_gaps,a->dropped,a->tick_max/2,a->debt_max);
    a->prior_audible = a->audible;
    a->prior_stalled = a->stalled;
    a->prior_gaps = a->gaps;
    a->prior_swaps = sd0.swaps;
    a->tick_max = a->dropped = a->debt_max = 0;
}

// --sound-test only. A 25 kHz synthetic DMA source exercises the same
// VIDC registers, RAM, A/B handoff and resampler as the ROM path.
static void rpc_audio_demo(unsigned ms)
{
    static const int16_t half_sine[25] = {
        0,1027,2037,3016,3947,4815,5608,6312,6917,7412,
        7791,8047,8176,8176,8047,7791,7412,6917,6312,5608,
        4815,3947,3016,2037,1027
    };
    if (!sd0.initialized) {
        puts("SD0 test: left 500 Hz, then right 1000 Hz. Stops after two seconds.");
        video_write(0x03400000,0xb0000008);
        video_write(0x03400000,0xb1000003);
        sd0.logs = 36;
        sound_io(0x190,1,0xb0);
    }
    if (!(sd0.status & IOMD_DMA_STATUS_INTERRUPT)) return;
    unsigned bank = sd0.status & IOMD_DMA_STATUS_BUFFER;
    uint32_t base = 0x1000 * (1 + bank);
    int left = ms >= 200 && ms < 800, right = ms >= 1000 && ms < 1600;
    for (unsigned i = 0; i < 500; ++i) {
        unsigned j = (right ? i*2 : i) % 50;
        int sample = j < 25 ? half_sine[j] : -half_sine[j-25];
        main_ram[base/4+i] = left ? (uint32_t)sample << 16 : right ? (uint16_t)sample : 0;
    }
    sound_io(0x180 + 8*bank,1,RAM + base);
    sound_io(0x184 + 8*bank,1,500*4 - 16);
}

// 28 banks with the 3.70 boot DMA settings. Leave IRQs unserviced for 25 ms
// at boot or 4 ms on the desktop. The left channel checks frequency and
// the non-zero right channel detects even a single inserted silent frame.
// As on the ROM path, program END before the in-place conversion finishes.
static void rpc_audio_burst_test(struct rpc_audio *a, uint32_t *ring, uint32_t *status)
{
    unsigned wait = 0, pos = 0, first = 0, last = 0;
    unsigned finish = 0, base = 0;
    rpc_audio_start(a,ring,status,0);
    sd0.hz = 20833;
    sd0.logs = 36;
    sound_io(0x190,1,0xb0);
    for (unsigned ms = 1; ms <= 1600; ++ms) {
        if ((sd0.status & IOMD_DMA_STATUS_INTERRUPT) &&
            ++wait == (rpc_realtime ? 4 : 25)) {
            unsigned b = sd0.status & IOMD_DMA_STATUS_BUFFER;
            if (finish) fatal("SD0 switched during refill\n");
            base = 0x6000 + b*4096;
            if (pos < 208*28) memset(main_ram+base/4,0x71,208);
            sound_io(0x180+8*b,1,RAM+base);
            sound_io(0x184+8*b,1,0x330);
            finish = ms+3;
            wait = 0;
        }
        if (ms == finish) {
            for (unsigned i = 208; i-- > 0;)
                main_ram[base/4+i] = pos >= 208*28 ? 0 :
                    ((pos+i)%50 < 25 ? 0x20001000u : 0xe0001000u);
            pos += 208;
            finish = 0;
        }
        unsigned read = a->written;
        rpc_audio_tick(a,2000*ms);
        if (a->written != read + 48) fatal("Wrong PCM transport rate\n");
        for (; read < a->written; ++read) {
            if (!ring[read & (PCM_FRAMES-1)]) continue;
            if (!first) first = read;
            else if (read != last+1) fatal("PCM discontinuity between banks\n");
            last = read;
        }
    }
    if (!a->changed || a->irq_late || a->gaps || a->queued ||
        a->audible < 13418 || a->audible > 13424 ||
        a->peak[0] != 8192 || a->peak[1] != 4096 ||
        a->crossings[0] != 83 || a->crossings[1] ||
        (rpc_realtime ? first > 4800 : a->stalled < 25000))
        fatal("PCM burst length, playback rate or prebuffer failed\n");
}

static void rpc_audio_latch_test(struct rpc_audio *a, uint32_t *ring, uint32_t *status)
{
    unsigned saved_mode = arm.mode;
    rpc_audio_start(a,ring,status,0);
    a->delay = 0;
    sd0.hz = 20833;
    unsigned before = sd0.swaps;
    sound_io(0x190,1,0xb0);
    sound_io(0x180,1,RAM+0x6000);
    rpc_audio_tick(a,2000);
    if (a->remaining || a->captured || sd0.swaps != before)
        fatal("SD0 used a stale END after CUR\n");
    sound_io(0x184,1,0x330);
    memset(main_ram+0x6000/4,0x7f,832);
    arm.mode = IRQ;
    for (unsigned ms = 2; ms <= 12; ++ms) rpc_audio_tick(a,ms*2000);
    if (a->queued || !a->hold || a->captured || sd0.swaps != before)
        fatal("SD0 reused an unfinished IRQ buffer\n");
    memset(main_ram+0x6000/4,0,832);
    arm.mode = SUPERVISOR;
    rpc_audio_tick(a,26000);
    if (a->queued || a->changed != 1 || a->captured != 1 || sd0.swaps != before+1)
        fatal("SD0 included temporary sample data\n");
    sound_io(0x188,1,RAM+0x7000);
    sound_io(0x18c,1,0x330);
    rpc_audio_tick(a,28000);
    if (!a->hold || !a->credit) fatal("Missing SD0 transfer\n");
    sound_io(0x190,1,0xb0);
    rpc_audio_tick(a,30000);
    if (a->hold || a->credit || a->remaining || a->captured != 1)
        fatal("SD0 retained a pending transfer across reset\n");
    arm.mode = saved_mode;
    puts("PASS: SD0 split CUR/END, delayed IRQ conversion and partial-bank reset");
}

static void rpc_audio_selftest(void)
{
    // Synthetic DMA across a page boundary would expose any off-by-one.
    static uint32_t ring[PCM_FRAMES], status[PCM_CONTROL+1];
    struct rpc_audio a;
    __typeof__(sd0) saved = sd0;
    __typeof__(bank_dma) dma = bank_dma;
    uint32_t scr = display.raw[0xb1];
    rpc_audio_start(&a,ring,status,0);
    rpc_audio_tick(&a,125);
    rpc_audio_tick(&a,3000);
    if (a.written != 72 || (uint16_t)*a.control != 1 || a.audible)
        fatal("PCM clock or block publication failed\n");
    a.delay = 0;
    sd0.hz = 24000;
    display.raw[0xb1] = 2;
    sound_io(0x190,1,0xb0);
    sound_io(0x180,1,RAM + 128*MIB - 16);
    sound_io(0x184,1,0xff0);
    sound_io(0x188,1,RAM + 128*MIB);
    sound_io(0x18c,1,0);
    for (int i = 0; i < 4; ++i) main_ram[128*MIB/4 - 4+i] = 0x80007ffe;
    rpc_audio_tick(&a,3500);
    if (ring[72] || a.queued != 7 || a.fifo[0] != 0xc0003fff || a.fifo[6] != 0x80007ffe ||
        a.written != 84 || a.stalled || a.audible || sd0.swaps != saved.swaps+1 ||
        !(sd0.status & IOMD_DMA_STATUS_BUFFER) || !(bank_dma.status & IOMD_IRQDMA_SOUND_0))
        fatal("PCM stereo, resampling, IRQ or starvation failed\n");
    rpc_audio_tick(&a,7500);
    if (ring[80] || a.stalled != 4 || a.queued != 7) fatal("PCM missed deadline handling failed\n");
    sound_io(0x18c,1,0);
    rpc_audio_tick(&a,13500);
    if (a.audible || sd0.skipped != saved.skipped+1 ||
        (sd0.status & IOMD_DMA_STATUS_BUFFER) || sd0.swaps != saved.swaps+2)
        fatal("Invalid DMA page or buffer switch failed\n");
    sd0.control = 0;
    a.written = 0xffffffc0;
    rpc_audio_tick(&a,50000);
    if (!a.late || a.written != 416 || (uint16_t)*a.control != 6 || a.audible != 7 ||
        ring[PCM_FRAMES-64] != 0xc0003fff || ring[PCM_FRAMES-1] || ring[73])
        fatal("PCM wrap or host delay failed\n");
    int live = rpc_realtime;
    rpc_audio_latch_test(&a,ring,status);
    for (rpc_realtime = 0; rpc_realtime <= 1; ++rpc_realtime)
        rpc_audio_burst_test(&a,ring,status);
    rpc_realtime = live;
    puts("PASS: 28 SD0 banks at 20833 Hz, 25/4 ms IRQ delays, 3 ms in-place refill");
    sd0 = saved;
    bank_dma = dma;
    display.raw[0xb1] = scr;
    sync_lines();
    puts("PASS: stereo SD0 PCM, resampling, A/B IRQ, RAM bounds, starvation and DDR wrap");
}
