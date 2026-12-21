// SPDX-License-Identifier: GPL-2.0-only
// SoundDMA regression. No ROM, actual DDR, FPGA, or guest data involved.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>
#include <math.h>

enum {
    BANK_FRAMES = 208, NOTES = 28, DURATION_MS = 850,
    FRAMES = DURATION_MS * 48, TICKS_PER_MS = 8,
    FILL_FROM = 1*TICKS_PER_MS, FILL_TO = 3*TICKS_PER_MS
};
struct recording {
    uint32_t samples[FRAMES];
    unsigned first, last, nonzero, mismono, swaps, gaps;
};
static uint32_t clean[NOTES * BANK_FRAMES];
static void put_clean(uint32_t *dst, unsigned block, unsigned begin, unsigned end)
{
    while (end > begin) {
        --end;
        dst[end] = block < NOTES ? clean[block * BANK_FRAMES + end] : 0;
    }
}

static void record(struct recording *rec, int live, int dirty)
{
    uint32_t ring[PCM_FRAMES] = {0}, status[PCM_CONTROL+1] = {0};
    struct rpc_audio a;
    unsigned read = 0, armed_at = 0, block = 0, issued = 0, left = 0;
    uint32_t *dst = NULL;
    memset(rec, 0, sizeof *rec);
    memset(&sd0, 0, sizeof sd0);
    memset(&bank_dma, 0, sizeof bank_dma);
    memset(main_ram + 0x6000/4, 0, 8192);
    bank_dma.mask = IOMD_IRQDMA_SOUND_0;
    rpc_pcm_live = 1;
    rpc_realtime = live;
    arm.mode = SUPERVISOR;
    sd0.logs = 36;
    // RISC OS 16-bit sound. Check both CD and VIDC clock selections,
    // including the normal 48 microsecond sample period for the bell.
    video_write(0x03400000,0xb1000002);
    video_write(0x03400000,0xb0000002);
    assert(sd0.hz == 44100);
    video_write(0x03400000,0xb000000a);
    video_write(0x03400000,0xb1000003);
    assert(sd0.hz == 20833);
    rpc_audio_start(&a,ring,status,0);
    sound_io(0x190,1,0xb0);
    for (unsigned t = 1; t <= DURATION_MS*TICKS_PER_MS; ++t) {
        if (sd0.status & IOMD_DMA_STATUS_INTERRUPT) {
            assert(!dst); // Never signal another transfer inside the same fill IRQ.
            unsigned b = sd0.status & IOMD_DMA_STATUS_BUFFER;
            assert(b == (issued & 1u));
            unsigned base = 0x6000 + b*4096;
            block = issued++;
            arm.mode = IRQ;
            sound_io(0x180 + 8*b,1,RAM + base);
            sound_io(0x184 + 8*b,1,BANK_FRAMES*4 - 16);
            dst = main_ram + base/4;
            left = BANK_FRAMES;
            armed_at = t;
            if (dirty && block < NOTES) {
                // In-place packed legacy data in the first 208 bytes. Leave the
                // rest unchanged until the backward pass reaches each word.
                for (unsigned i = 0; i < BANK_FRAMES/4; ++i)
                    dst[i] = 0x7d119331u ^ (i*0x00100203u) ^ (block*0x00040201u);
            } else put_clean(dst,block,0,BANK_FRAMES);
        }
        // Both runs spend exactly the same time in IRQ mode. Only the time of
        // the writes to guest memory differs. Leave the IRQ after 3 ms.
        if (dst && t - armed_at >= FILL_FROM) {
            unsigned next = BANK_FRAMES * (FILL_TO - (t-armed_at))/(FILL_TO - FILL_FROM);
            if (dirty && block < NOTES) put_clean(dst,block,next,left);
            left = next;
            if (!left) {
                arm.mode = SUPERVISOR;
                dst = NULL;
            }
        }
        rpc_audio_tick(&a,t*(2000ull/TICKS_PER_MS));
        assert(a.written >= read && a.written <= FRAMES && a.written-read <= PCM_FRAMES);
        while (read < a.written) {
            uint32_t p = ring[read & (PCM_FRAMES-1)];
            rec->samples[read] = p;
            if (p) {
                if (!rec->nonzero++) rec->first = read;
                rec->last = read;
                rec->mismono += (p >> 16) != (uint16_t)p;
            }
            ++read;
        }
    }
    rec->gaps = a.gaps;
    rec->swaps = sd0.swaps;
    assert(read == FRAMES && issued > NOTES && a.late == 0);
}

// Estimate the output frequency from rising crossings in the middle of
// the reference tone. The independent measurement rate is the FPGA's
// 25.2 MHz clock divided by 525. Ignore attack and release.
static double tone_hz(const struct recording *rec)
{
    unsigned count = 0;
    double first = 0, last = 0;
    for (unsigned i=rec->first+480; i+480 < rec->last; ++i) {
        int x = (int16_t)rec->samples[i-1], y = (int16_t)rec->samples[i];
        if (x >= 0 || y < 0) continue;
        last = i-1 - (double)x/(y-x);
        if (!count++) first = last;
    }
    assert(count > 2);
    return (count-1)*(25200000.0/525)/(last-first);
}

// A full song would be impractical in CI. Repeated bank stalls over 4.8 s
// expose cumulative drift that the 280 ms bell regression cannot detect.
// Nonzero right channel is a witness for single-frame holes in the output.
enum { SONG_BANKS=480, SONG_MS=5400, SONG_SAMPLES=SONG_MS*48 };
enum scenario { DIRECT, MASKED, CONVERSION, RENDER, ALL };
static void stream(enum scenario which)
{
    static uint32_t reference[SONG_SAMPLES];
    uint32_t ring[PCM_FRAMES] = {0}, status[PCM_CONTROL+1] = {0};
    struct rpc_audio a;
    unsigned read=0, issued=0, waiting=0, done=0, differences=0;
    uint32_t *dst=NULL, bank[BANK_FRAMES];
    memset(&sd0,0,sizeof sd0);
    memset(&bank_dma,0,sizeof bank_dma);
    bank_dma.mask = IOMD_IRQDMA_SOUND_0;
    rpc_pcm_live = rpc_realtime = 1;
    arm.mode = SUPERVISOR;
    sd0.logs = 36;
    video_write(0x03400000,0xb000000a);
    video_write(0x03400000,0xb1000003);
    rpc_audio_start(&a,ring,status,0);
    sound_io(0x190,1,0xb0);
    for (unsigned t=1; t<=SONG_MS*TICKS_PER_MS; ++t) {
        // Simulate a 15 ms host pause, then service the actual elapsed
        // time in a single call, including any DMA deadline in between.
        if ((which == RENDER || which == ALL) && t%2000==717 && t>1600 && t<39000)
            t += 15*TICKS_PER_MS - 1;
        if ((sd0.status & IOMD_DMA_STATUS_INTERRUPT) &&
            (!waiting || t>=waiting)) {
            assert(!dst);
            if (!waiting && (which == MASKED || which == ALL) &&
                issued < SONG_BANKS && issued%25==12) {
                waiting = t + 23*TICKS_PER_MS;
            } else {
                waiting=0;
                unsigned b=sd0.status & IOMD_DMA_STATUS_BUFFER;
                assert(b==(issued & 1u));
                unsigned base=0x6000 + b*4096;
                sound_io(0x180+8*b,1,RAM+base);
                sound_io(0x184+8*b,1,BANK_FRAMES*4-16);
                dst=main_ram+base/4;
                for (unsigned i=0; i<BANK_FRAMES; ++i) {
                    unsigned pos=issued*BANK_FRAMES+i;
                    bank[i]=issued>=SONG_BANKS ? 0 :
                        ((pos*19u & 0x7fffu)<<16) | (1+pos%16384);
                }
                // Busy IRQ, descriptor already installed. An early read
                // would leak this temporary conversion pattern into music.
                done=t;
                if ((which == CONVERSION || which == ALL) &&
                    issued<SONG_BANKS && issued%25==22) {
                    arm.mode=IRQ;
                    memset(dst,0x71,sizeof bank);
                    done+=23*TICKS_PER_MS;
                }
                ++issued;
            }
        }
        if (dst && t>=done) {
            memcpy(dst,bank,sizeof bank);
            arm.mode=SUPERVISOR;
            dst=NULL;
        }
        rpc_audio_tick(&a,t*(2000ull/TICKS_PER_MS));
        assert(a.written-read<=PCM_FRAMES && a.written<=SONG_SAMPLES);
        for (; read<a.written; ++read) {
            uint32_t v=ring[read & (PCM_FRAMES-1)];
            if (which == DIRECT) reference[read]=v;
            else differences += v!=reference[read];
        }
    }
    printf("Series case=%d frames=%u missed=%llu gaps=%u different=%u active=%llu\n",
           which,read,a.stalled,a.gaps,differences,a.audible);
    assert(read==SONG_SAMPLES && issued>SONG_BANKS && a.audible>229900);
    assert(!differences && !a.gaps && !a.stalled && !a.dropped);
}

// The guest cannot always keep up. Force an unrecoverable gap, verify
// both ramps and check that diagnostics still report the missed time.
static void underrun(void)
{
    struct rpc_audio a;
    uint32_t ring[PCM_FRAMES]={0}, status[PCM_CONTROL+1]={0};
    uint32_t amplitude=0x5dc0a240; // +24000, -24000
    rpc_realtime=1;
    rpc_audio_start(&a,ring,status,0);
    sound_io(0x190,1,0xb0);
    a.delay=0;
    a.playing=a.nonzero=a.queued=1;
    a.fifo[0]=amplitude;
    rpc_audio_tick(&a,4000);
    assert(a.gaps==1 && a.written==96 && !a.playing && !a.queued);
    for (unsigned i=0; i<=48; ++i) {
        int left=(int16_t)(ring[i]>>16), right=(int16_t)ring[i];
        assert(abs(left-(24000-(int)i*500))<=1 && abs(left+right)<=1);
    }
    for (unsigned i=49; i<96; ++i) assert(!ring[i]);
    a.nonzero=a.queued=PCM_LIVE;
    for (unsigned i=1; i<=PCM_LIVE; ++i) a.fifo[i]=amplitude;
    rpc_audio_tick(&a,6000);
    for (unsigned i=0;i<48;++i) {
        int left=(int16_t)(ring[i+96]>>16), right=(int16_t)ring[i+96];
        assert(abs(left-((int)i+1)*500)<=1 && abs(left+right)<=1);
    }
    assert(a.gaps==1 && a.playing && ring[143]==amplitude);
    rpc_audio_tick(&a,66000);
    assert(a.written==144+960 && a.dropped==480 && a.late==1 && a.stalled==0 && a.debt==1104);
    rpc_audio_stats(&a);
    assert(a.gaps==1 && !a.tick_max && !a.dropped && !a.debt_max);
    puts("PASS: live SD0 gap ramps and host/guest deadline counters");
}

int main(void)
{
    static struct recording golden, delayed;
    main_ram = calloc(1,128*MIB);
    assert(main_ram);
    for (unsigned i = 0; i < NOTES * BANK_FRAMES; ++i) {
        int16_t v = (int16_t)lround(7900.0 * sin((i+0.25)*2.0*M_PI*440.0/20833.0));
        clean[i] = (uint32_t)(uint16_t)v * 0x10001u;
    }
    for (int live = 0; live <= 1; ++live) {
        record(&golden,live,0);
        record(&delayed,live,1);
        assert(golden.nonzero > 13300 && golden.nonzero < 13430 && !golden.mismono);
        unsigned different = 0, left = 0, right = 0;
        for (unsigned i=0; i < FRAMES; ++i) {
            uint32_t d = golden.samples[i] ^ delayed.samples[i];
            different += !!d;
            left += !!(d >> 16);
            right += !!(d & 0xffff);
        }
        printf("SD0 %s comparisons=%u frames_different=%u samples_different=%u"
               " (L=%u,R=%u) golden_active_span=%u first=%u/%u last=%u/%u"
               " damaged_mono=%u swaps=%u/%u gaps=%u/%u\n",
               live ? "live" : "boot",FRAMES,different,left+right,left,right,
               golden.last-golden.first+1,golden.first,delayed.first,golden.last,delayed.last,
               delayed.mismono,golden.swaps,delayed.swaps,golden.gaps,delayed.gaps);
        assert(golden.swaps == delayed.swaps && !golden.gaps && !delayed.gaps);
        assert(!different && !delayed.mismono);
        assert(golden.last-golden.first+1 == 13421 && golden.swaps == 80);
        double hz = tone_hz(&delayed);
        assert(fabs(hz-440.0) < 0.05);
        printf("PASS: SD0 %s reference 440 Hz, measured %.3f Hz at 48000 Hz\n",
               live ? "live" : "boot",hz);
    }
    for (unsigned i=DIRECT; i<=ALL; ++i) stream(i);
    puts("PASS: SD0 stereo stream, 480 banks, masked IRQ, slow conversion and host pauses");
    underrun();
    free(main_ram);
}
