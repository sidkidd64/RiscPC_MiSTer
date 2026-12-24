// SPDX-License-Identifier: GPL-2.0-only
// Test v72's idle host polls with a clock driven by an independent trace.
// Both paths keep the real timer, PCM carry, DMA bank and IRQ code.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(x) do { if (!(x)) fatal("Clock72 failed at %d\n",__LINE__); } while (0)

static struct rpc_audio out;
static uint32_t samples[PCM_FRAMES],control[PCM_CONTROL+1];
static const uint64_t base_tick=(UINT64_C(1)<<33)-90;

static void early_boundaries(void)
{
    uint64_t now=base_tick+200;
    sd0.hz=20833;
    sd0.initialized=1;
    sd0.control=0x20;
    rpc_audio_start(&out,samples,control,base_tick);
    out.delay=0; out.hold=480; out.serial=1; out.remaining=208;
    out.hz=sd0.hz; out.credit=100;
    for (unsigned i=1;i<=5;i+=2) {
        char opt[2]={'0'+i,0};
        setenv("RISCPC_CADENCE",opt,1);
        rpc_cadence_start(base_tick);
        rpc_cadence_audio(&out,now);
        REQUIRE(!cadence.idle_pcm && out.tick==base_tick);
    }
    unsetenv("RISCPC_CADENCE");
    rpc_cadence_start(base_tick);
    REQUIRE(cadence.idle_pcm && rpc_idle_hold(&out,now));
#define DENY(field,bad) do { uint64_t old=(field); (field)=(bad); \
        rpc_cadence_audio(&out,now); REQUIRE(out.tick==base_tick); (field)=old; } while (0)
    DENY(rpc_stream_active,1); DENY(rpc_realtime,0); DENY(cadence.io,1);
    DENY(arm.event,1); DENY(arm.mode,16|IRQ); DENY(arm.mode,16|FIQ);
    DENY(out.hold,0); DENY(out.serial,0); DENY(out.remaining,0);
    DENY(out.playing,1); DENY(out.queued,1); DENY(out.fade_in,1);
    DENY(out.fade_out,1); DENY(out.retry,1); DENY(out.delay,1);
    DENY(out.debt,1); DENY(out.last_input,now-1999999);
    DENY(sd0.initialized,0); DENY(sd0.control,0); DENY(sd0.generation,1);
    DENY(out.hz,41666); DENY(sd0.hz,41666);
    DENY(out.credit,348);
    out.probed=1;
    DENY(out.credit,468);
#undef DENY
    // Exercise every possible frame remainder around the old deadline,
    // just before the earliest permitted RAM observation and capture.
    unsigned cases=0;
    for (unsigned probe=0;probe<2;++probe) {
        unsigned credit=probe ? 467 : 347;
        for (unsigned dt=159;dt<=250;dt++) for (unsigned carry=0;carry<125;carry++) {
            out.probed=probe; out.credit=credit; out.tick=base_tick;
            out.written=0; out.carry=carry;
            unsigned frames=(3*dt+carry)/125;
            rpc_cadence_audio(&out,base_tick+dt);
            REQUIRE(out.tick==base_tick+(dt>=160 ? dt : 0));
            REQUIRE(out.written==(dt>=160 ? frames : 0));
            REQUIRE(out.credit==credit+out.written);
            rpc_cadence_audio(&out,base_tick+dt+250);
            REQUIRE(out.written==frames+6 && out.credit==credit+out.written);
            REQUIRE(out.carry==(3*dt+carry)%125 && out.probed==probe);
            REQUIRE(out.hold==480 && !out.captured && !out.audible && !out.debt);
            REQUIRE(!out.queued && !out.gaps && !out.stalled && !sd0.swaps);
            ++cases;
        }
    }
    printf("PASS: %u exact silent frame splits at probe and capture limits\n",cases);
}

static unsigned simulate(unsigned previous,unsigned hz,unsigned stall)
{
    const unsigned slices=262144;
    uint64_t now=base_tick,link=base_tick+2000;
    uint32_t seed=0x72a11ceu;
    if (previous) setenv("RISCPC_CADENCE","5",1);
    else unsetenv("RISCPC_CADENCE");
    rpc_cadence_start(now);
    memset(&cadence.stats,0,sizeof cadence.stats);
    rpc_last_tick=now;
    video_ctrl=0x20; display.bounds=15;
    display.raw[0x84]=640; display.raw[0x94]=480;
    rpc_field_phase=frame_edges=frame_ticks=flyback=0;
    clocks[0]=(struct countdown){19999,19999,2,0};
    clocks[1]=(struct countdown){65535,65535,3,0};
    bank_a.mask=bank_a.status=0;
    bank_dma.mask=IOMD_IRQDMA_SOUND_0;
    sd0.logs=36; sd0.hz=hz; sd0.swaps=0;
    display.raw[0xb1]=3;
    rpc_audio_start(&out,samples,control,now);
    sound_io(0x190,1,0xb0);
    probe_running=1;
    unsigned reads=0;
    for (unsigned i=0;i<slices;i++) {
        seed=1664525u*seed+1013904223u;
        uint64_t dt=17+seed%11;
        if (stall && i%1919==1000) dt+=6800;
        now+=dt;
        if (sd0.status & IOMD_DMA_STATUS_INTERRUPT) {
            unsigned b=sd0.status & IOMD_DMA_STATUS_BUFFER;
            unsigned pos=0x6000+b*4096;
            unsigned size=hz==20833 ? 208 : 440;
            sound_io(0x180+8*b,1,RAM+pos);
            sound_io(0x184+8*b,1,size*4-16);
            cadence.io=1;
        }
        if (i+1<slices && rpc_cadence_skip()) {
            if (!stall) REQUIRE(now-out.tick<250 && now<link);
            continue;
        }
        ++reads;
        rpc_cadence_audio(&out,now);
        rpc_sync(now);
        rpc_cadence_next(now,link,&out);
        if (now>=link) link=now+2000;
        REQUIRE(now-out.tick<250 && (uint64_t)out.written*125+out.carry==(out.tick-base_tick)*3);
    }
    probe_running=0;
    REQUIRE(!out.dropped && !out.gaps && !out.stalled && !out.audible);
    REQUIRE(out.captured && sd0.swaps && rpc_last_tick==now);
    REQUIRE(clocks[0].expiries==(now-base_tick)/20000);
    REQUIRE(clocks[1].expiries==(now-base_tick)/65536);
    REQUIRE(frame_edges==(now-base_tick)*6/200000);
    REQUIRE(!!cadence.stats.early_pcm==(!previous && hz==20833));
    return reads;
}

int main(void)
{
    rpc_input_reset();
    rpc_batch.trace=0; rpc_realtime=rpc_pcm_live=1;
    arm.mode=16|SUPERVISOR;
    rpc_profile=&rpc_profiles[0];
    main_ram=calloc(1,65536);
    REQUIRE(main_ram);
    early_boundaries();
    for (unsigned stall=0;stall<2;stall++) for (unsigned fast=0;fast<2;fast++) {
        unsigned hz=fast ? 41666 : 20833;
        unsigned old=simulate(1,hz,stall);
        unsigned updated=simulate(0,hz,stall);
        printf("Clock72 synthetic hz=%u stalls=%u slices=262144 polls71=%u polls72=%u early_pcm=%u\n",
               hz,stall,old,updated,cadence.stats.early_pcm);
        REQUIRE(fast ? updated==old : updated*10<old*8);
    }
    free(main_ram);
    puts("PASS: 2097152 slices, 20833/41666 Hz, timer edges, IRQ, deadlines and stalls");
    return 0;
}
