// SPDX-License-Identifier: GPL-2.0-only
// Hardware desktop only. Feed the FPGA 64 stereo frames per DDR burst.
// RISC OS SoundDMA (PRM chapter 132) stores signed left in bits 31..16
// and right in bits 15..0. Do not send legacy logarithmic VIDC bytes.
enum {
    PCM_BASE = 0x34010000, PCM_FRAMES = 4096,
    PCM_RATE = 48000, PCM_CONTROL = IB_HEADER + 1
};
struct rpc_audio {
    volatile uint32_t *ring, *control;
    unsigned long long tick, audible, stalled;
    uint32_t epoch, previous, written, published;
    unsigned carry, phase, delay, source, remaining, serial, hz, late;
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

static uint32_t rpc_audio_sample(struct rpc_audio *a)
{
    if (!sd0.initialized || !(sd0.control & 0x20)) {
        a->remaining = a->previous = a->phase = 0;
        return 0;
    }
    if (a->delay) { --a->delay; return 0; }
    if (!a->remaining) {
        unsigned slot = (sd0.status & IOMD_DMA_STATUS_BUFFER) * 2;
        uint32_t page = sd0.addr[slot] & 0xfffff000u;
        unsigned start = sd0.addr[slot] & 0xff0;
        unsigned end = (sd0.addr[slot+1] & 0xff0) + 16;
        unsigned n = end > start ? (end - start)/4 : 0;
        // A 4 KiB aligned RAM page always contains the entire transfer.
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
        if (!a->serial) a->previous = 0;
    }
    uint32_t in = a->serial ? main_ram[a->source] : 0;
    uint32_t out = a->previous || in ? rpc_blend(a->previous, in, a->phase) : 0;
    a->phase += a->hz;
    while (a->phase >= PCM_RATE) {
        a->phase -= PCM_RATE;
        a->previous = a->serial ? main_ram[a->source] : 0;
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
    if (out) ++a->audible;
    return out;
}

static void rpc_audio_tick(struct rpc_audio *a, unsigned long long tick)
{
    unsigned long long dt = tick - a->tick;
    if (dt < 250) return;
    a->tick = tick;
    // At 2 MHz each group of 125 ticks produces exactly three frames.
    // Bound the catch-up after a host delay to 10 ms of audio.
    if (dt > 20000) { ++a->late; dt = 20000; }
    unsigned units = (unsigned)dt * 3 + a->carry;
    a->carry = units % 125;
    for (unsigned n = units / 125; n; --n) {
        // Acknowledge one completion at a time. The FPGA prebuffer
        // lets the CPU rearm a DMA bank without inserting silence at
        // every IRQ. When it lags by over 2 ms, drop only the excess.
        if (sd0.initialized && (sd0.control & 0x20) && !a->delay &&
            (sd0.status & IOMD_DMA_STATUS_INTERRUPT)) {
            if (n <= 96) {
                a->carry += n * 125;
                break;
            }
            ++a->stalled;
            a->ring[a->written++ & (PCM_FRAMES-1)] = 0;
            a->remaining = a->previous = 0;
            continue;
        }
        a->ring[a->written++ & (PCM_FRAMES-1)] = rpc_audio_sample(a);
    }
    rpc_audio_publish(a);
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
    if (ring[72] || ring[73] != 0xc0003fff || ring[79] != 0x80007ffe ||
        a.written != 80 || a.stalled || a.audible != 7 || sd0.swaps != saved.swaps+1 ||
        !(sd0.status & IOMD_DMA_STATUS_BUFFER) || !(bank_dma.status & IOMD_IRQDMA_SOUND_0))
        fatal("PCM stereo, resampling, IRQ or starvation failed\n");
    rpc_audio_tick(&a,7500);
    if (ring[80] || a.stalled != 4) fatal("PCM missed deadline handling failed\n");
    sound_io(0x180,1,RAM);
    rpc_audio_tick(&a,13500);
    if (a.audible != 7 || sd0.skipped != saved.skipped+1 ||
        (sd0.status & IOMD_DMA_STATUS_BUFFER) || sd0.swaps != saved.swaps+2)
        fatal("Invalid DMA page or buffer switch failed\n");
    sd0.control = 0;
    a.written = 0xffffffc0;
    rpc_audio_tick(&a,50000);
    if (!a.late || a.written != 512 || (uint16_t)*a.control != 8 ||
        ring[PCM_FRAMES-1] || ring[73]) fatal("PCM wrap or host delay failed\n");
    sd0 = saved;
    bank_dma = dma;
    display.raw[0xb1] = scr;
    sync_lines();
    puts("PASS: stereo SD0 PCM, resampling, A/B IRQ, RAM bounds, starvation and DDR wrap");
}
