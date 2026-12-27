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
// Optional 87 sound build. The preset and live video mode select the
// experiment, never a guess based on the amplitude of other programs.
enum { JAS_ONE = 512, JAS_MAX = 48*JAS_ONE, JAS_CEILING = 9216 };
struct rpc_jas_audio {
    unsigned enabled, gain, hold;
    uint32_t last;
    unsigned frames, boosted, limited, in_peak, out_peak;
    int lo[2], hi[2];
    // Signed per-channel correction at 48x. Keep the unamplified FIFO
    // intact for ordinary output, mode changes, fades and limiter recovery.
    uint16_t correction[PCM_FIFO];
    unsigned corrected, raw_frames, raw_peak, raw_steps, raw_seam;
    unsigned raw_levels[16];
};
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
    unsigned long long armed, stable;
    unsigned rewrites, revised, probed, forced;
    unsigned gain, levels[2], clipped, resumed, retry;
    unsigned prior_irq_late, prior_captured, prior_hz, prior_scr, bank_frames, jumps;
    uint32_t fifo[PCM_FIFO];
    unsigned take, queued, debt, playing, gaps, nonzero;
    unsigned long long last_input;
    uint32_t last_pcm;
    unsigned fade_out, fade_in;
    unsigned long long tick_max, dropped, prior_stalled, prior_audible;
    unsigned prior_gaps, prior_swaps, debt_max;
    unsigned metered, peak[2], crossings[2];
    int last[2];
    struct rpc_jas_audio jas;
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
    // Only the live output is boosted. The boot chime and diagnostic
    // left/right tones retain their original reference level.
    const char *level = getenv("RISCPC_AUDIO_GAIN");
    a->gain = level && !strcmp(level,"2") ? 2 : level && !strcmp(level,"4") ? 4 : 1;
    rpc_sound_calls = (struct rpc_sound_calls){0};
    const char *name = getenv("RISCPC_TRACE_NAME");
    if (a->gain == 1 && name &&
        (!strcmp(name,"JasDoom87") || !strcmp(name,"JasDoomP87"))) {
        a->jas.enabled = rpc_sound_calls.enabled = 1;
        a->jas.gain = JAS_MAX;
        puts("JasAudio87 armed mode=320x200/8 gain_max=48 ceiling=9216 precision=late");
    }
    rpc_audio_publish(a);
}

static uint32_t rpc_blend(uint32_t x, uint32_t y, unsigned phase)
{
    int w = (int)(phase * 32768u / PCM_RATE);
    int l = (int16_t)(x >> 16) * (32768-w) + (int16_t)(y >> 16) * w;
    int r = (int16_t)x * (32768-w) + (int16_t)y * w;
    return ((uint32_t)(l >> 15) << 16) | (uint16_t)(r >> 15);
}

static inline int rpc_jas_mode(void)
{
    return rpc_realtime && wimp_init && display.bounds == 15 &&
        (video_ctrl & 0x20) && vidc_depth(display.raw[0xe0]) == 8 &&
        (display.raw[0x84] & 0x3ffe) - (display.raw[0x83] & 0x3ffe) == 320 &&
        (display.raw[0x94] & 0x1fff) - (display.raw[0x93] & 0x1fff) == 200;
}

// 48000 / 48 = 1000. Keep the weighted sum exact, apply the
// existing gain and round only once, symmetrically about zero.
// At most 192 * 48000 in magnitude on this path.
static inline int rpc_jas_mix(int x, int y, int phase)
{
    int sum = x*(PCM_RATE-phase) + y*phase;
    return (sum + (sum<0 ? -500 : 500))/1000;
}

// A Q15 interpolation followed by a floor and a 48x boost can lose
// almost 48 output counts. Retain the difference in two signed bytes.
// Even the worst Q15 phase error adds <1 count for these endpoints.
static inline uint16_t rpc_jas_correction(uint32_t x, uint32_t y,
                                          unsigned phase, uint32_t coarse)
{
    int l0=(int16_t)(x>>16), r0=(int16_t)x, l1=(int16_t)(y>>16), r1=(int16_t)y;
    if (abs(l0)>192 || abs(l1)>192 || abs(r0)>192 || abs(r1)>192) return 0;
    int dl=rpc_jas_mix(l0,l1,phase)-48*(int16_t)(coarse>>16);
    int dr=rpc_jas_mix(r0,r1,phase)-48*(int16_t)coarse;
    return ((unsigned)(uint8_t)dl << 8) | (uint8_t)dr;
}

// Inspect a stable, serial guest bank exactly once before resampling.
// Aggregate extrema and distinct nonzero levels across both channels.
// The bitset is never printed. Values outside +/-255 only affect peak.
static void rpc_jas_bank(struct rpc_audio *a)
{
    struct rpc_jas_audio *j=&a->jas;
    uint32_t prev=a->previous;
    for (unsigned i=0; i<a->remaining; ++i) {
        uint32_t v=a->bank[i];
        if (v) ++j->raw_frames;
        if (v || prev) for (unsigned shift=0; shift<=16; shift+=16) {
            int value=(int16_t)(v>>shift);
            unsigned mag=abs(value), delta=abs(value-(int16_t)(prev>>shift));
            if (mag>j->raw_peak) j->raw_peak=mag;
            if (mag && mag<=255) {
                unsigned bit=(unsigned)(value+255);
                j->raw_levels[bit>>5] |= 1u<<(bit&31);
            }
            unsigned *max=i ? &j->raw_steps : &j->raw_seam;
            if (delta>*max) *max=delta;
        }
        prev=v;
    }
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
    a->bank_frames = n;
    if (n && page - RAM < rpc_ram_bytes) {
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
    a->stable = a->armed = a->tick;
    a->revised = a->probed = 0;
    a->sfr = display.raw[0xb0] & 255;
    a->scr = display.raw[0xb1] & 255;
    unsigned period = (n*PCM_RATE - a->phase + a->hz-1)/a->hz;
    a->hold = period < PCM_RATE/100 ? period : PCM_RATE/100;
    // Compare with the final bank before allowing any samples through.
    memcpy(a->bank,main_ram+a->source,n*sizeof(uint32_t));
}

// A live bank is at most 4 KiB. Track the most recent observed change
// without keeping a guest pointer or comparing adjacent banks.
static void rpc_audio_observe(struct rpc_audio *a)
{
    size_t bytes = a->remaining * sizeof(uint32_t);
    const uint32_t *p = main_ram+a->source;
    if (memcmp(a->bank,p,bytes)) {
        memcpy(a->bank,p,bytes);
        a->stable = a->tick;
        ++a->revised;
    }
}

static inline unsigned rpc_audio_settle(const struct rpc_audio *a)
{
    return a->hold < 144 ? a->hold*10 : 1500;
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
    if (a->credit < a->hold) {
        // Establish a reference before the normal deadline. Timely
        // in-place conversions then cost no extra presentation latency.
        if (rpc_realtime && !a->probed && a->credit >= a->hold*3/4) {
            a->probed = 1;
            rpc_audio_observe(a);
        }
        return 0;
    }
    // Even a full bank of catch-up time can coincide with a guest IRQ.
    // Wait for in-place conversion before copying the bank. Allow
    // one live prebuffer for a busy mixer. Keep the boot limit intact.
    if ((arm.mode & 15) == IRQ) {
        if (a->tick - a->armed < (rpc_realtime ? 80000u : 40000u)) return 0;
        ++a->irq_late;
    }
    // The IRQ dispatcher can call a mixer in SVC mode. Guest code may
    // still be expanding packed sound to stereo when the deadline passes,
    // especially while catching up after a pause. A second observation
    // must agree before the snapshot is played. Compare exactly this
    // bank, never padding or adjacent banks. At most 0.75 ms of quiet,
    // scaled down for very short transfers, within the 40 ms deadline.
    rpc_audio_observe(a);
    if (rpc_realtime) {
        if (a->tick-a->stable < rpc_audio_settle(a)) {
            if (a->tick-a->armed < 80000u) return 0;
            ++a->forced;
        }
    }
    if (a->jas.enabled && rpc_jas_mode()) rpc_jas_bank(a);
    ++a->captured;
    if (a->revised) ++a->changed;
    if (a->revised>1) ++a->rewrites;
    // Large discontinuities are evidence for inspection. Sharp attacks
    // are valid too, so count them without filtering the guest samples.
    if (abs((int16_t)a->bank[0] - (int16_t)a->previous) > 16384 ||
        abs((int16_t)(a->bank[0]>>16) - (int16_t)(a->previous>>16)) > 16384)
        ++a->jumps;
    a->source = 0;
    a->hold = 0;
    return 1;
}

static uint32_t rpc_audio_sample(struct rpc_audio *a, uint16_t *correction)
{
    uint32_t in = a->serial ? a->bank[a->source] : 0;
    uint32_t out = a->previous || in ? rpc_blend(a->previous, in, a->phase) : 0;
    if (a->jas.enabled && (a->previous || in) && rpc_jas_mode())
        *correction=rpc_jas_correction(a->previous,in,a->phase,out);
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

// Linked stereo limiter. Up to 192 counts, apply the full gain. Above
// that, reduce it immediately. Never attenuate already loud frames.
// Hold for 100 ms and restore one Q9 step per frame (~0.5 s), including
// silent time. Unsigned subtraction tolerates the 32-bit ring wrap.
static inline uint32_t rpc_jas_level(struct rpc_jas_audio *j, uint32_t frame,
                                     int l, int r, unsigned peak, uint16_t correction)
{
    unsigned elapsed = frame - j->last;
    j->last = frame;
    if (elapsed > PCM_RATE) elapsed = PCM_RATE;
    unsigned held = elapsed < j->hold ? elapsed : j->hold;
    j->hold -= held;
    j->gain += elapsed - held;
    if (j->gain > JAS_MAX) j->gain = JAS_MAX;
    unsigned allowed = peak <= JAS_CEILING/48 ? JAS_MAX :
                       peak >= JAS_CEILING ? JAS_ONE : JAS_CEILING*JAS_ONE/peak;
    if (allowed < JAS_MAX && j->gain >= allowed) {
        j->gain = allowed;
        j->hold = PCM_RATE/10;
    }
    int out_l=l*(int)j->gain/JAS_ONE, out_r=r*(int)j->gain/JAS_ONE;
    if (correction && j->gain==JAS_MAX) {
        out_l += (int8_t)(correction>>8);
        out_r += (int8_t)correction;
        ++j->corrected;
    }
    unsigned out=abs(out_l)>abs(out_r) ? abs(out_l) : abs(out_r);
    if (!out) return 0;
    // The historical meter describes the integer FIFO. A sub-unit
    // interpolation may now be audible even when that FIFO held zero.
    if (!peak) peak=1;
    if (j->gain < JAS_MAX) ++j->limited;
    if (j->gain > JAS_ONE) ++j->boosted;
    if (peak > j->in_peak) j->in_peak = peak;
    if (out > j->out_peak) j->out_peak = out;
    if (!j->frames || l < j->lo[0]) j->lo[0] = l;
    if (!j->frames || r < j->lo[1]) j->lo[1] = r;
    if (!j->frames || l > j->hi[0]) j->hi[0] = l;
    if (!j->frames || r > j->hi[1]) j->hi[1] = r;
    ++j->frames;
    return ((uint32_t)out_l << 16) | (uint16_t)out_r;
}

// Count *frames* that need saturation, not samples. Read the peaks
// before gain so the log also shows how much headroom the guest left.
static inline uint32_t rpc_audio_adjust(struct rpc_audio *a, uint32_t v, uint16_t correction)
{
    int l = (int16_t)(v >> 16), r = (int16_t)v;
    unsigned left = abs(l), right = abs(r);
    if (left > a->levels[0]) a->levels[0] = left;
    if (right > a->levels[1]) a->levels[1] = right;
    if (a->jas.enabled && rpc_jas_mode())
        return rpc_jas_level(&a->jas,a->written,l,r,left > right ? left : right,correction);
    if (a->gain == 1 || !rpc_realtime || !wimp_init) return v;
    l *= (int)a->gain;
    r *= (int)a->gain;
    if (l > 32767 || l < -32768 || r > 32767 || r < -32768) {
        ++a->clipped;
        l = l > 32767 ? 32767 : l < -32768 ? -32768 : l;
        r = r > 32767 ? 32767 : r < -32768 ? -32768 : r;
    }
    return ((uint32_t)l<<16) | (uint16_t)r;
}

static inline uint32_t rpc_audio_level(struct rpc_audio *a, uint32_t v)
{
    return rpc_audio_adjust(a,v,0);
}

// Consume only elapsed host time. The cadence wrapper may service a
// silent hold early, but the same integer carry owns every PCM frame.
static void rpc_audio_service(struct rpc_audio *a, unsigned long long tick)
{
    unsigned long long dt = tick - a->tick;
    a->tick = tick;
    // Long rendering or scheduler stalls advance the FPGA clock without
    // running the guest mixer. The same bytes across a stall therefore
    // cannot certify a stable bank. Require fresh observations after it,
    // keeping the original arm time so the 40 ms deadline still applies.
    if (rpc_realtime && a->hold && dt >= 4000) a->stable = tick;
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
        a->hold = a->credit = a->debt = a->retry = 0;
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
            uint16_t correction=0;
            uint32_t v = rpc_audio_sample(a,&correction);
            if (v && !a->reported && rpc_pcm_live) {
                a->reported = 1;
                printf("SD0 first signal SCR=%02x SFR=%02x serial16=%u source_Hz=%u output_Hz=%u\n",
                       a->scr,a->sfr,a->serial,a->hz,PCM_RATE);
            }
            // Do not fill the prebuffer with idle silence before a note.
            if (!v && !correction && !a->queued && !a->playing) continue;
            unsigned pos=(a->take+a->queued++) & (PCM_FIFO-1);
            a->fifo[pos]=v;
            if (a->jas.enabled) a->jas.correction[pos]=correction;
            a->nonzero += (v || correction);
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
    // A real underrun has already interrupted playback. Waiting another
    // full 40 ms compounds the hole, often several times a second when
    // a demo exceeds the guest CPU budget. Resume after 2 ms of samples
    // or a short complete bank. Fresh starts still use the full prefill.
    if (flush || tick-a->last_input > 200000) a->retry = 0;
    unsigned resume = a->retry && (a->queued >= 2*PCM_FADE ||
                                   (!a->remaining && a->queued));
    // Finish the down ramp even if more PCM arrives in under 1 ms.
    // Switching straight to the first quiet up-ramp sample would click.
    if (a->queued && !a->fade_out &&
        (flush || resume || a->queued >= (rpc_realtime ? PCM_LIVE : PCM_BOOT))) {
        if (resume) ++a->resumed;
        a->retry = 0;
        a->playing = 1;
    }

    // The FPGA always receives a paced 48 kHz stream. Keep separate
    // counters for missed source deadlines and actual FIFO underruns.
    for (unsigned n = 0; n < frames; ++n) {
        uint32_t v = 0;
        uint16_t correction=0;
        if (a->playing) {
            if (a->queued) {
                unsigned pos=a->take++ & (PCM_FIFO-1);
                v=a->fifo[pos];
                if (a->jas.enabled) correction=a->jas.correction[pos];
                --a->queued;
                if (v || correction) --a->nonzero;
                if (a->fade_in) {
                    correction=0;
                    a->fade_out = 0;
                    v = rpc_blend(0,v,(PCM_FADE - --a->fade_in)*(PCM_RATE/PCM_FADE));
                }
                a->last_pcm = v;
            } else {
                if (!flush) {
                    ++a->gaps;
                    // Down/up ramps soften the two discontinuities of a
                    // genuine underrun. Never stretch an on-time stream.
                    if (rpc_realtime) {
                        a->fade_out = a->fade_in = PCM_FADE;
                        a->retry = 1;
                    }
                }
                a->playing = 0;
            }
        }
        if (a->fade_out)
            v = rpc_blend(0,a->last_pcm,--a->fade_out*(PCM_RATE/PCM_FADE));
        if (a->metered < PCM_RATE/10) rpc_audio_meter(a,v);
        if (correction) v=rpc_audio_adjust(a,v,correction);
        else if (v) v=rpc_audio_level(a,v);
        a->audible += v != 0;
        a->ring[a->written++ & (PCM_FRAMES-1)] = v;
    }
    // Once only trailing silence remains there is no reason to carry
    // startup latency into later sounds. An exactly empty FIFO can still
    // be refilled on the next call without any gap in the output.
    if (!a->nonzero && a->queued) a->playing = a->queued = 0;
    rpc_audio_publish(a);
}

static inline void rpc_audio_tick(struct rpc_audio *a, unsigned long long tick)
{
    if (tick-a->tick>=250) rpc_audio_service(a,tick);
}

// Interval counters for demo playback. Always reset after the Live
// sample so the idle desktop does not inherit startup peaks.
static void rpc_audio_stats(struct rpc_audio *a)
{
    struct rpc_jas_audio *j = &a->jas;
    if (j->enabled && (j->frames || j->raw_frames || rpc_jas_mode())) {
        unsigned levels=0;
        for (unsigned i=0; i<16; ++i) {
            unsigned bits=j->raw_levels[i];
            while (bits) { ++levels; bits &= bits-1; }
            j->raw_levels[i]=0;
        }
        printf("JasSource87 active=%u peak=%u levels255=%u step=%u seam=%u corrected=%u\n",
               j->raw_frames,j->raw_peak,levels,j->raw_steps,j->raw_seam,j->corrected);
        j->raw_frames=j->raw_peak=j->raw_steps=j->raw_seam=j->corrected=0;
        printf("JasAudio87 signal=%u boosted=%u limited=%u peak_in=%u peak_out=%u "
               "span_L=%d span_R=%d\n",j->frames,j->boosted,j->limited,
               j->in_peak,j->out_peak,j->hi[0]-j->lo[0],j->hi[1]-j->lo[1]);
        j->frames = j->boosted = j->limited = j->in_peak = j->out_peak = 0;
        j->hi[0] = j->lo[0] = j->hi[1] = j->lo[1] = 0;
    }
    if (j->enabled && rpc_realtime && wimp_init) {
        struct rpc_sound_calls *c=&rpc_sound_calls;
        if (c->midi || c->cd_play || c->linear || c->volume || c->voices || rpc_jas_mode())
            printf("JasCalls87 midi=%u midi_tx=%u cd_play=%u linear=%u volume=%u voices=%u\n",
                   c->midi,c->tx,c->cd_play,c->linear,c->volume,c->voices);
        *c=(struct rpc_sound_calls){.enabled=1};
    }
    if (rpc_realtime && (a->audible != a->prior_audible ||
                         a->gaps != a->prior_gaps || a->dropped || a->rewrites ||
                         a->forced || a->irq_late != a->prior_irq_late ||
                         a->prior_hz != sd0.hz || a->prior_scr != display.raw[0xb1]))
        printf("SD0 interval serial16=%u banks=%u signal=%llu missed=%llu "
               "gaps=%u host_drop=%llu tick_max_us=%llu debt_peak=%u "
               "source_Hz=%u peak=%u/%u gain=%u clipped=%u "
               "rewrites=%u/%u forced=%u irq_late=%u resumed=%u "
               "bank_frames=%u jumps=%u\n",
               !!(display.raw[0xb1] & 2),sd0.swaps-a->prior_swaps,
               a->audible-a->prior_audible,a->stalled-a->prior_stalled,
               a->gaps-a->prior_gaps,a->dropped,a->tick_max/2,a->debt_max,
               sd0.hz,a->levels[0],a->levels[1],a->gain,a->clipped,
               a->rewrites,a->captured-a->prior_captured,a->forced,
               a->irq_late-a->prior_irq_late,a->resumed,a->bank_frames,a->jumps);
    a->prior_hz = sd0.hz;
    a->prior_scr = display.raw[0xb1];
    a->jumps = 0;
    a->levels[0] = a->levels[1] = a->clipped = 0;
    a->resumed = a->rewrites = a->forced = 0;
    a->prior_captured = a->captured;
    a->prior_irq_late = a->irq_late;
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
    sound_io(0x180,1,RAM + rpc_ram_bytes - 16);
    sound_io(0x184,1,0xff0);
    sound_io(0x188,1,RAM + rpc_ram_bytes);
    sound_io(0x18c,1,0);
    for (int i = 0; i < 4; ++i) main_ram[rpc_ram_bytes/4 - 4+i] = 0x80007ffe;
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
