// SPDX-License-Identifier: GPL-2.0-only
// Exercise both channels at the output of the resampler and at the ring.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>

static struct rpc_audio stream87;
static uint32_t samples87[PCM_FRAMES], status87[PCM_CONTROL+1];

static void begin87(const char *preset)
{
    if (preset) assert(!setenv("RISCPC_TRACE_NAME",preset,1));
    else assert(!unsetenv("RISCPC_TRACE_NAME"));
    rpc_audio_start(&stream87,samples87,status87,0);
}

static uint32_t pair87(int l, int r)
{
    return ((uint32_t)l << 16) | (uint16_t)r;
}

static uint32_t emit87(uint32_t v)
{
    uint32_t out = v ? rpc_audio_level(&stream87,v) : 0;
    ++stream87.written;
    return out;
}

int main(void)
{
    struct rpc_audio *a = &stream87;
    const uint32_t quiet = pair87(-174,104), loud = pair87(-32768,32767);
    const uint32_t raised = pair87(-8352,4992);
    assert(!unsetenv("RISCPC_AUDIO_GAIN"));
    video_ctrl = 0x78;
    display.bounds = 15;
    display.raw[0x83] = 128;
    display.raw[0x84] = 448;
    display.raw[0x93] = 33;
    display.raw[0x94] = 233;
    display.raw[0xe0] = 0xe000146a;
    rpc_realtime = wimp_init = 1;
    const char *names[] = { NULL, "", "RMA87", "SD87", "SDP87", "JasDoom87x", "JasDoom86" };
    for (unsigned i=0; i<sizeof names/sizeof *names; ++i) {
        begin87(names[i]);
        assert(!a->jas.enabled && emit87(quiet)==quiet && emit87(loud)==loud);
    }
    begin87("JasDoomP87");
    rpc_realtime=0; assert(emit87(quiet)==quiet); rpc_realtime=1;
    wimp_init=0; assert(emit87(quiet)==quiet); wimp_init=1;
    display.bounds=7; assert(emit87(quiet)==quiet); display.bounds=15;
    video_ctrl=0; assert(emit87(quiet)==quiet); video_ctrl=0x78;
    display.raw[0xe0]^=0x20; assert(emit87(quiet)==quiet); display.raw[0xe0]^=0x20;
    display.raw[0x84]+=320; assert(emit87(quiet)==quiet); display.raw[0x84]-=320;
    display.raw[0x94]+=40; assert(emit87(quiet)==quiet); display.raw[0x94]-=40;
    assert(a->jas.frames==0 && emit87(quiet)==raised);
    assert(!setenv("RISCPC_AUDIO_GAIN","2",1));
    begin87("JasDoom87");
    assert(!a->jas.enabled && emit87(quiet)==pair87(-348,208));
    assert(emit87(loud)==loud && a->clipped==1);
    assert(!unsetenv("RISCPC_AUDIO_GAIN"));

    begin87("JasDoom87");
    // Three populated frames and one zero at the real DDR write point.
    a->queued=4; a->nonzero=3;
    a->fifo[0]=quiet; a->fifo[1]=0; a->fifo[2]=pair87(60,-60); a->fifo[3]=pair87(1,-1);
    rpc_audio_service(a,2000);
    assert(a->written==48 && a->audible==3 && !a->gaps && !a->clipped);
    assert(samples87[0]==raised && !samples87[1] && samples87[2]==pair87(2880,-2880));
    assert(samples87[3]==pair87(48,-48));
    for (unsigned i=4; i<48; ++i) assert(!samples87[i]);
    assert(a->levels[0]==174 && a->levels[1]==104);
    assert(a->jas.boosted==3 && !a->jas.limited && a->jas.out_peak==8352);
    assert(a->jas.hi[0]-a->jas.lo[0]==234 && a->jas.hi[1]-a->jas.lo[1]==164);
    rpc_audio_stats(a);
    assert(!a->jas.frames && !a->jas.out_peak && !a->jas.hi[1]);
    for (int i=-192; i<=192; ++i)
        assert(emit87(pair87(i,-i))==pair87(48*i,-48*i));

    a->written=0xfffffff0u;
    assert(emit87(loud)==loud);
    rpc_audio_stats(a);
    for (unsigned i=0; i<PCM_RATE/10; ++i) assert(emit87(quiet)==quiet);
    assert(emit87(quiet)!=raised && a->jas.gain>JAS_ONE);
    for (unsigned i=0; i<PCM_RATE; ++i) assert(!emit87(0));
    assert(emit87(quiet)==raised);
    // Verify independent attacks on all signed 16-bit values in each
    // stereo position, including the negative full-scale asymmetry.
    for (int i=-32768; i<=32767; ++i) {
        for (int swap=0; swap<2; ++swap) {
            int l=swap ? i/2 : i, r=swap ? i : i/2;
            a->written+=PCM_RATE;
            uint32_t v=emit87(pair87(l,r));
            unsigned peak=abs(i), limit=peak>9216 ? peak : 9216;
            int x=(int16_t)(v>>16), y=(int16_t)v;
            assert((unsigned)abs(x)<=limit && (unsigned)abs(y)<=limit);
            assert(abs(x)>=abs(l) && abs(y)>=abs(r));
            assert(x==(int)(l*(int)a->jas.gain)/512 && y==(int)(r*(int)a->jas.gain)/512);
            if (peak<=192) assert(v==pair87(l*48,r*48));
            if (peak>=9216) assert(v==pair87(l,r));
        }
    }
    assert(a->jas.limited && !a->clipped);
    begin87("JasDoom87");
    assert(emit87(quiet)==raised);
    display.raw[0x94]=633;
    assert(emit87(quiet)==quiet);
    puts("PASS: JasAudio87 profile, mode, boot, DDR, silence, meter, limiter, recovery, wrap and signed stereo sweep");
    return 0;
}
