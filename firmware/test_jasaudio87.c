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

static void precision87(void)
{
    struct rpc_audio *a=&stream87;
    begin87("JasDoom87");
    // All 48,000 phases, including halfway ties and very quiet samples.
    // The independent oracle uses 64-bit arithmetic on the exact ratio.
    const int edges[][2]={{0,1},{1,0},{111,-52},{-192,192},{-1,2},{52,52}};
    for (unsigned i=0; i<sizeof edges/sizeof *edges; ++i) {
        int x=edges[i][0], y=edges[i][1];
        for (int p=0; p<PCM_RATE; ++p) {
            uint32_t first=pair87(x,-x), last=pair87(y,-y);
            uint32_t coarse=rpc_blend(first,last,p);
            uint16_t delta=rpc_jas_correction(first,last,p,coarse);
            long long ref=48LL*(x*(PCM_RATE-p)+y*p);
            int expected=(int)((llabs(ref)+PCM_RATE/2)/PCM_RATE);
            if (ref<0) expected=-expected;
            uint32_t got=rpc_audio_adjust(a,coarse,delta);
            assert(got==pair87(expected,-expected));
            ++a->written;
        }
    }
    assert(a->jas.corrected && !a->jas.limited && a->jas.out_peak==9216);
    assert(!rpc_jas_correction(pair87(193,0),0,1,0));
    assert(!rpc_jas_correction(0,pair87(0,-32768),1,0));
    begin87("JasDoomP87");
    // A sub-unit positive sample must survive even with zero integer FIFO.
    a->queued=a->nonzero=1; a->jas.correction[0]=24u<<8;
    rpc_audio_service(a,2000);
    assert(samples87[0]==pair87(24,0) && a->audible==1 && !a->nonzero);
    assert(a->jas.frames==1 && a->jas.out_peak==24);
    // Transition with queued precision data: never apply gain outside 320.
    a->queued=a->nonzero=1; a->fifo[1]=pair87(5,-9);
    a->jas.correction[1]=24u<<8;
    display.raw[0x94]+=280;
    rpc_audio_service(a,4000);
    assert(samples87[48]==pair87(5,-9) && !a->nonzero);
    display.raw[0x94]-=280;
    assert(emit87(pair87(31000,-30000))==pair87(31000,-30000));
    assert(rpc_audio_adjust(a,pair87(-1,0),24)==pair87(-1,0));

    begin87("JasDoom87");
    a->previous=pair87(-2,1); a->remaining=4;
    a->bank[0]=pair87(6,0); a->bank[1]=pair87(6,-1);
    a->bank[2]=0; a->bank[3]=pair87(1,1);
    rpc_jas_bank(a);
    assert(a->jas.raw_frames==3 && a->jas.raw_peak==6);
    assert(a->jas.raw_steps==6 && a->jas.raw_seam==8);
    assert(a->jas.raw_levels[254>>5] & (1u<<(254&31)));
    assert(a->jas.raw_levels[256>>5] & 1);
    // Direct and X forms. Never use real music data or guest pointers.
    rpc_swi_observe(0xef0404c0); rpc_swi_observe(0xef0604c9);
    rpc_swi_observe(0xef0404de); rpc_swi_observe(0xef0604df);
    rpc_swi_observe(0xef04124b); rpc_swi_observe(0xef06124c);
    rpc_swi_observe(0xef040145); rpc_swi_observe(0xef060180);
    rpc_swi_observe(0xef040186); rpc_swi_observe(0xef060189);
    rpc_swi_observe(0xef0404bf); rpc_swi_observe(0xef040500);
    assert(rpc_sound_calls.midi==4 && rpc_sound_calls.tx==2 && rpc_sound_calls.cd_play==2);
    assert(rpc_sound_calls.linear==1 && rpc_sound_calls.volume==1 && rpc_sound_calls.voices==2);
    rpc_audio_stats(a);
    assert(!a->jas.raw_frames && !a->jas.raw_peak && !a->jas.raw_levels[8]);
    assert(!rpc_sound_calls.midi && !rpc_sound_calls.tx && rpc_sound_calls.enabled);
    rpc_realtime=0; rpc_swi_observe(0xef0404c0); rpc_realtime=1;
    assert(!rpc_sound_calls.midi);
    begin87("SD87");
    rpc_swi_observe(0xef0404c0);
    assert(!rpc_sound_calls.midi && !a->jas.enabled);
    puts("PASS: JasPrecision87 288000 phase pairs, fractional FIFO, mode, limiter, raw meter and SWI counts");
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
    precision87();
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
