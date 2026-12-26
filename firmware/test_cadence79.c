// SPDX-License-Identifier: GPL-2.0-only
// Feed the v78 and v79 policies the same synthetic host intervals. Compare
// service boundaries and PCM bytes, independently of host or guest speed.
#define main firmware_main
#include "icebird.c"
#undef main
#define CHECK(x) do { if (!(x)) fatal("Cadence79 failed at %d: %s\n",__LINE__,#x); } while (0)

enum { SLICES79=262144 };
static const uint64_t start79=(UINT64_C(1)<<34)-50;
static struct rpc_audio out;
static uint32_t samples79[PCM_FRAMES],control79[PCM_CONTROL+1];

static void setup79(unsigned active,unsigned base)
{
    if (base) setenv("RISCPC_CADENCE","7",1);
    else unsetenv("RISCPC_CADENCE");
    rpc_cadence_start(start79);
    CHECK(cadence.enabled && cadence.quiet75);
    memset(&cadence.stats,0,sizeof cadence.stats);
    probe_running=active ? PROBE_SCENE78 : PROBE_DESKTOP;
#ifndef RPC_BASE78
    cadence79.scene_polls=cadence79.scene_skipped=0;
#endif
    rpc_stream_active=active;
    video_ctrl=0x78;
    display.bounds=15;
    display.raw[0x83]=128; display.raw[0x84]=128+(active ? 320 : 800);
    display.raw[0x93]=33; display.raw[0x94]=33+(active ? 480 : 600);
    display.raw[0x80]=0x80000188; display.raw[0x90]=0x9000020b;
    display.raw[0xd0]=0xd0001404;
    display.raw[0xe0]=active ? 0xe000149c : 0xe000146c;
    display.raw[0xb1]=3;
    rpc_field_phase=frame_edges=frame_ticks=flyback=0;
    rpc_last_tick=start79;
    clocks[0]=(struct countdown){19999,19999,2,0};
    clocks[1]=(struct countdown){65535,65535,3,0};
    bank_a.mask=IOMD_IRQA_TIMER_0 | IOMD_IRQA_TIMER_1 | IOMD_IRQA_FLYBACK;
    bank_a.status=0;
    bank_dma.mask=IOMD_IRQDMA_SOUND_0;
    sd0.logs=36; sd0.hz=active ? 41666 : 20833; sd0.swaps=0;
    rpc_audio_start(&out,samples79,control79,start79);
    sound_io(0x190,1,0xb0);
}

#ifndef RPC_BASE78
static void gates79(void)
{
    setup79(1,0);
    uint64_t now=start79+1000;
    arm.event=sd0.status=0;
    out.tick=now; out.hold=480; out.serial=1; out.remaining=440;
    out.hz=sd0.hz; out.credit=347; out.generation=sd0.generation; out.delay=0;
    out.playing=1; out.queued=2*PCM_FADE;
#define PLAN79() do { cadence.last=now-40; rpc_cadence_next(now,now+2000,&out); } while (0)
#define DENY79(field,bad) do { unsigned old=(field); (field)=(bad); \
        PLAN79(); CHECK(!cadence.remaining); (field)=old; } while (0)
    PLAN79(); CHECK(cadence.remaining==4);
    DENY79(out.credit,348); DENY79(out.hold,479); DENY79(out.remaining,436);
    DENY79(out.serial,0); DENY79(out.hz,20833); DENY79(out.generation,sd0.generation+1);
    DENY79(out.playing,0); DENY79(out.queued,2*PCM_FADE-1);
    DENY79(out.retry,1); DENY79(out.delay,1); DENY79(out.debt,1);
    DENY79(out.fade_in,1); DENY79(out.fade_out,1); DENY79(sd0.programming,1);
    DENY79(sd0.status,IOMD_DMA_STATUS_INTERRUPT); DENY79(sd0.control,0);
    DENY79(arm.event,1); DENY79(rpc_stream_active,0); DENY79(rpc_realtime,0);
    DENY79(display.raw[0x84],768); DENY79(display.raw[0xe0],0xe000146c);
    DENY79(display.raw[0x90],0); DENY79(clocks[0].count,131);
    DENY79(clocks[1].count,131); DENY79(rpc_field_phase,200000-6*132);
    out.probed=1; out.credit=467;
    PLAN79(); CHECK(cadence.remaining==4); DENY79(out.credit,468);
    for (unsigned age=0;age<=250;age++) for (unsigned left=0;left<=260;left++) {
        out.tick=now-age; cadence.last=now-40;
        rpc_cadence_next(now,now+left,&out);
        unsigned skip=cadence.remaining;
        if (skip) {
            CHECK(skip<=4 && age+90+42*(skip-1)<250 && 90+42*skip<left);
            CHECK(rpc_cadence_skip());
            rpc_hid.nedge=1; CHECK(!rpc_cadence_skip()); rpc_hid.nedge=0;
            cadence.skipped=0;
        } else CHECK(age>=160 || left<=132);
    }
#undef PLAN79
#undef DENY79
}
#endif

static uint32_t reference79[2*SLICES79];
struct result79 { unsigned polls,live_skips,frames,hash,timing; };
static struct result79 run79(unsigned active,unsigned trace,unsigned base)
{
    setup79(active,base);
    struct result79 r={0};
    uint64_t now=start79,link=now+2000;
    unsigned seed=0x790123;
    for (unsigned i=0;i<SLICES79;i++) {
        if (bank_a.status) { bank_a.status=0; sync_lines(); }
        if (sd0.status & IOMD_DMA_STATUS_INTERRUPT) {
            unsigned b=sd0.status & IOMD_DMA_STATUS_BUFFER;
            unsigned addr=0x6000+b*4096,n=active ? 440 : 208;
            for (unsigned k=0;k<n;k++)
                main_ram[addr/4+k]=active ? 0x1234abcdU+(k+sd0.swaps)*317u : 0;
            sound_io(0x180+8*b,1,RAM+addr);
            sound_io(0x184+8*b,1,n*4-16);
            cadence.io=1;
        }
        seed=1664525u*seed+1013904223u;
        now+=trace==1 ? 40 : trace==3 ? 41+seed%16 : 16+seed%25;
        if (trace==2 && i%1223==27) now+=6800;
        uint64_t elapsed=now-start79;
        if (i+1<SLICES79 && rpc_cadence_skip()) {
            if (out.playing) ++r.live_skips;
            if (trace!=2) {
                CHECK(now-out.tick<250 && now<link);
                CHECK(clocks[0].expiries==elapsed/20000);
                CHECK(clocks[1].expiries==elapsed/65536);
                CHECK(frame_edges==elapsed*6/200000);
                CHECK(!flyback || frame_ticks+(now-rpc_last_tick)<2000);
            }
            continue;
        }
        ++r.polls;
        uint64_t prior=out.tick;
        rpc_cadence_audio(&out,now);
        if (out.tick!=prior) r.timing=r.timing*33u+(unsigned)elapsed;
        // A stall can land in a group and shift later service times.
        // Drain the partial last period at the same end point before
        // comparing every stereo word, including the stalled trace.
        if (i+1==SLICES79 && now>out.tick) rpc_audio_service(&out,now);
        while (r.frames<out.written) {
            uint32_t v=samples79[r.frames&(PCM_FRAMES-1)];
            CHECK(r.frames<2*SLICES79);
            if (base) reference79[r.frames]=v;
            else CHECK(reference79[r.frames]==v);
            r.hash=r.hash*33u+v;
            ++r.frames;
        }
        rpc_sync(now);
        rpc_cadence_next(now,link,&out);
        if (now>=link) link=now+2000;
        CHECK(clocks[0].expiries==elapsed/20000 && clocks[0].count==19999-elapsed%20000);
        CHECK(clocks[1].expiries==elapsed/65536 && clocks[1].count==65535-elapsed%65536);
        CHECK(frame_edges==elapsed*6/200000 && rpc_field_phase==elapsed*6%200000);
        CHECK(flyback==(frame_edges!=0 && frame_ticks<2000));
        CHECK((uint64_t)out.written*125+out.carry==(out.tick-start79)*3);
    }
    CHECK(!out.gaps && !out.dropped && !out.stalled && !!out.audible==active);
    CHECK(out.captured && sd0.swaps && rpc_last_tick==now);
#ifndef RPC_BASE78
    CHECK(cadence79.scene_polls==(active ? r.polls : 0));
    CHECK(cadence79.scene_skipped==(active ? SLICES79-r.polls : 0));
#endif
    return r;
}

int main(void)
{
    unsetenv("RISCPC_BASE74");
    rpc_input_reset();
    rpc_batch.trace=0; rpc_realtime=rpc_pcm_live=1;
    arm.mode=16|SUPERVISOR;
    rpc_profile=&rpc_profiles[0];
    main_ram=calloc(1,65536);
    CHECK(main_ram);
#ifndef RPC_BASE78
    gates79();
#endif
    for (unsigned active=0;active<=1;active++) for (unsigned trace=0;trace<4;trace++) {
        struct result79 a=run79(active,trace,1),b=run79(active,trace,0);
        printf("Cadence79 active=%u trace=%u slices=%u polls78=%u polls79=%u live_skips=%u "
               "frames=%u hash=%08x timing=%08x\n",
               active,trace,SLICES79,a.polls,b.polls,b.live_skips,b.frames,b.hash,b.timing);
        CHECK(!a.live_skips && a.frames==b.frames && a.hash==b.hash);
        if (active && trace!=2) CHECK(a.timing==b.timing);
#ifndef RPC_BASE78
        if (active && trace!=3) CHECK(b.live_skips>SLICES79/3 && b.polls<a.polls);
        if (!active && trace==3) CHECK(b.polls<a.polls);
#else
        CHECK(a.polls==b.polls && a.hash==b.hash && a.timing==b.timing);
#endif
    }
    free(main_ram);
    puts("PASS: live SD0 holds, desktop, PCM bytes, timer and link deadlines, injected stalls");
}
