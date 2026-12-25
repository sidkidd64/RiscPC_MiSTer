// SPDX-License-Identifier: GPL-2.0-only
// One deterministic wall-clock trace per pair. Compare the v74 policy
// with wide groups on held silent banks. Never equate fewer polls to
// a measured desktop speedup.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(x) do { if (!(x)) fatal("Cadence75 failed at %d\n",__LINE__); } while (0)

static struct rpc_audio out;
static uint32_t samples75[PCM_FRAMES],control75[PCM_CONTROL+1];
static const uint64_t base75=(UINT64_C(1)<<34)-50;
enum { SLICES75=262144 };

static void setup75(unsigned width,unsigned hz,int base)
{
    if (base) setenv("RISCPC_BASE74","1",1); else unsetenv("RISCPC_BASE74");
    rpc_cadence_start(base75);
    REQUIRE(cadence.enabled && cadence.idle_pcm);
#ifdef RPC_CADENCE75
    REQUIRE(cadence.quiet75==!base);
#endif
    memset(&cadence.stats,0,sizeof cadence.stats);
    probe_running=1;
    video_ctrl=0x78;
    display.bounds=15;
    display.raw[0x83]=128; display.raw[0x84]=128+width;
    display.raw[0x93]=33; display.raw[0x94]=33+(width==800 ? 600 : 480);
    display.raw[0x80]=0x80000188; display.raw[0x90]=0x9000020b;
    display.raw[0xd0]=0xd0001404;
    display.raw[0xe0]=width==320 ? 0xe000149c : 0xe000146c;
    display.raw[0xb1]=3;
    rpc_field_phase=frame_edges=frame_ticks=flyback=0;
    rpc_last_tick=base75;
    clocks[0]=(struct countdown){19999,19999,2,0};
    clocks[1]=(struct countdown){65535,65535,3,0};
    bank_a.mask=IOMD_IRQA_TIMER_0 | IOMD_IRQA_TIMER_1 | IOMD_IRQA_FLYBACK;
    bank_a.status=0;
    bank_dma.mask=IOMD_IRQDMA_SOUND_0;
    sd0.logs=36; sd0.hz=hz; sd0.swaps=0;
    rpc_audio_start(&out,samples75,control75,base75);
    sound_io(0x190,1,0xb0);
}

#ifdef RPC_CADENCE75
static void admission75(void)
{
    setup75(800,20833,0);
    uint64_t now=base75+1000;
    arm.event=0;
    out.tick=now; out.hold=480; out.serial=1; out.remaining=208;
    out.hz=sd0.hz; out.credit=347; out.generation=sd0.generation; out.delay=0;
#define PLAN75() do { cadence.last=now-20; rpc_cadence_next(now,now+2000,&out); } while (0)
#define DENY75(field,bad) do { uint64_t old=(field); (field)=(bad); \
        PLAN75(); REQUIRE(cadence.remaining<=4); (field)=old; } while (0)
    PLAN75();
    REQUIRE(cadence.remaining==6);
    DENY75(out.tick,now-1); DENY75(out.credit,348);
    DENY75(out.debt,1); DENY75(out.playing,1); DENY75(out.queued,1);
    DENY75(out.last_input,now-1999999);
    DENY75(out.fade_in,1); DENY75(out.fade_out,1); DENY75(out.delay,1);
    DENY75(out.generation,sd0.generation+1); DENY75(sd0.hz,41666);
    DENY75(arm.event,1); DENY75(arm.mode,IRQ); DENY75(arm.mode,FIQ);
    DENY75(rpc_stream_active,1); DENY75(video_ctrl,0); DENY75(display.bounds,7);
    DENY75(display.raw[0xe0],0xe000149c); DENY75(display.raw[0x84],448);
    DENY75(clocks[0].count,335); DENY75(clocks[1].count,335);
    DENY75(rpc_field_phase,200000-6*336);
    out.probed=1; out.credit=467;
    PLAN75(); REQUIRE(cadence.remaining==6);
    DENY75(out.credit,468);
    cadence.last=now-20;
    rpc_cadence_next(now,now+336,&out);
    REQUIRE(cadence.remaining<=4);
    PLAN75();
    REQUIRE(cadence.remaining==6);
    for (unsigned i=0;i<5;i++) REQUIRE(rpc_cadence_skip());
    rpc_last_tick=rpc_now()-2;
    video_write(0x03400000,0xe000149c);
    REQUIRE(cadence.io && cadence.stats.catchups==1 && !rpc_cadence_skip());
#undef DENY75
#undef PLAN75
}
#endif

static unsigned run75(unsigned width,unsigned hz,unsigned stall,int base)
{
    setup75(width,hz,base);
    uint64_t now=base75,link=now+2000;
    unsigned reads=0,seed=0x75237;
    for (unsigned i=0;i<SLICES75;i++) {
        if (bank_a.status) {
            bank_a.status=0;
            sync_lines();
        }
        if (sd0.status & IOMD_DMA_STATUS_INTERRUPT) {
            unsigned b=sd0.status & IOMD_DMA_STATUS_BUFFER;
            sound_io(0x180+8*b,1,RAM+0x6000+b*4096);
            sound_io(0x184+8*b,1,(hz==20833 ? 208 : 440)*4-16);
            cadence.io=1;
        }
        seed=1664525u*seed+1013904223u;
        uint64_t dt=stall==2 ? 40 : 16+seed%10;
        if (stall==1 && i%1223==27) dt+=6800;
        now+=dt;
        uint64_t elapsed=now-base75;
        if (i+1<SLICES75 && rpc_cadence_skip()) {
            if (stall!=1) {
                REQUIRE(now-out.tick<250 && now<link);
                REQUIRE(clocks[0].expiries==elapsed/20000);
                REQUIRE(clocks[1].expiries==elapsed/65536);
                REQUIRE(frame_edges==elapsed*6/200000);
                REQUIRE(!flyback || frame_ticks+(now-rpc_last_tick)<2000);
            }
            continue;
        }
        ++reads;
        rpc_cadence_audio(&out,now);
        rpc_sync(now);
        rpc_cadence_next(now,link,&out);
        if (now>=link) link=now+2000;
        REQUIRE(clocks[0].expiries==elapsed/20000 && clocks[0].count==19999-elapsed%20000);
        REQUIRE(clocks[1].expiries==elapsed/65536 && clocks[1].count==65535-elapsed%65536);
        REQUIRE(frame_edges==elapsed*6/200000 && rpc_field_phase==elapsed*6%200000);
        REQUIRE(flyback==(frame_edges!=0 && frame_ticks<2000));
        REQUIRE((uint64_t)out.written*125+out.carry==(out.tick-base75)*3);
    }
    REQUIRE(!out.gaps && !out.dropped && !out.stalled && !out.audible);
    REQUIRE(out.captured && sd0.swaps && rpc_last_tick==now);
    REQUIRE(!cadence.stats.catchups);
#ifdef RPC_CADENCE75
    unsigned total=0;
    for (unsigned i=0;i<RPC_CADENCE_MAX;i++) total+=cadence.stats.groups[i]*(i+1);
    REQUIRE(total==SLICES75);
    REQUIRE(!!cadence.stats.groups[6]==(!base && hz==20833 && width!=320));
#endif
    return reads;
}
int main(void)
{
    unsetenv("RISCPC_CADENCE");
    rpc_input_reset();
    rpc_batch.trace=0; rpc_realtime=rpc_pcm_live=1;
    arm.mode=16|SUPERVISOR;
    rpc_profile=&rpc_profiles[0];
    main_ram=calloc(1,65536);
    REQUIRE(main_ram);
#ifdef RPC_CADENCE75
    admission75();
#endif
    const unsigned widths[]={800,640,320,800};
    for (unsigned mode=0;mode<4;mode++) for (unsigned stall=0;stall<3;stall++) {
        unsigned w=widths[mode],hz=mode==3 ? 41666 : 20833;
        unsigned a=run75(w,hz,stall,1),b=run75(w,hz,stall,0);
        printf("Cadence75 w=%u hz=%u trace=%u slices=%u polls74=%u polls75=%u\n",
               w,hz,stall,SLICES75,a,b);
#ifdef RPC_CADENCE75
        REQUIRE(mode<2 ? b<a : b==a);
#else
        REQUIRE(a==b);
#endif
    }
    free(main_ram);
    puts("PASS: held silent banks, 60 Hz desktop and scaled output, timers, PCM and stalls");
    return 0;
}
