// SPDX-License-Identifier: GPL-2.0-only
// Compare host poll grouping with a real timer update after every 200
// guest instructions, using identical synthetic elapsed times.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(x) do { if (!(x)) fatal("Cadence failed at %d\n",__LINE__); } while (0)

struct cadence_state {
    struct countdown timer[2];
    unsigned phase,fields,elapsed,pulse,addr,reloads,events,status;
};
static struct cadence_state sample_time(void)
{
    struct cadence_state s={{clocks[0],clocks[1]},rpc_field_phase,frame_edges,
        frame_ticks,flyback,cursor.addr,cursor.reloads,arm.event,bank_a.status};
    return s;
}
static void restore_time(struct cadence_state s)
{
    clocks[0]=s.timer[0]; clocks[1]=s.timer[1]; rpc_field_phase=s.phase;
    frame_edges=s.fields; frame_ticks=s.elapsed; flyback=s.pulse;
    cursor.addr=s.addr; cursor.reloads=s.reloads; arm.event=s.events; bank_a.status=s.status;
}
static void compare_time(struct cadence_state s)
{
    for (unsigned i=0;i<2;++i) {
        REQUIRE(clocks[i].count==s.timer[i].count && clocks[i].reload==s.timer[i].reload);
        REQUIRE(clocks[i].snapshot==s.timer[i].snapshot && clocks[i].expiries==s.timer[i].expiries);
    }
    REQUIRE(rpc_field_phase==s.phase && frame_edges==s.fields && frame_ticks==s.elapsed);
    REQUIRE(flyback==s.pulse && cursor.addr==s.addr && cursor.reloads==s.reloads);
    REQUIRE(arm.event==s.events && bank_a.status==s.status);
}

static struct rpc_audio out;
static uint32_t samples[PCM_FRAMES],control[PCM_CONTROL+1];
static unsigned simulate_cadence(unsigned rate,unsigned legacy)
{
    const unsigned slices=131072;
    const uint64_t start=UINT32_MAX-40;
    uint64_t now=start,link=now+2000,audio=now;
    video_ctrl=0x20;
    display.bounds=15;
    display.raw[0x84]=640; display.raw[0x94]=rate==6 ? 480 : 256;
    rpc_field_phase=frame_edges=frame_ticks=flyback=0;
    clocks[0]=(struct countdown){19999,15500,2,0};
    clocks[1]=(struct countdown){65535,8191,3,0};
    bank_a.mask=IOMD_IRQA_TIMER_0 | IOMD_IRQA_TIMER_1 | IOMD_IRQA_FLYBACK;
    bank_a.status=0;
    sync_lines();
    rpc_audio_start(&out,samples,control,now);
    rpc_last_tick=now;
    if (legacy) setenv("RISCPC_CADENCE","3",1);
    else unsetenv("RISCPC_CADENCE");
    rpc_cadence_start(now);
    REQUIRE(cadence.enabled && cadence.legacy==legacy);
    struct cadence_state reference=sample_time();
    memset(&cadence.stats,0,sizeof cadence.stats);
    probe_running=1;
    unsigned skipped=0,stalls=0;
    uint32_t seed=0xa11cea55;
    for (unsigned i=0;i<slices;++i) {
        // The guest acknowledges a delivered interrupt before resuming.
        if (!cadence.skipped) { bank_a.status=0; sync_lines(); }
        struct cadence_state before=sample_time();
        seed=1664525u*seed+1013904223u;
        uint64_t dt=20+seed%21;
        if (i%1153==1000) { dt+=1234567; ++stalls; }
        if (i==65000) { dt+=UINT64_C(1)<<33; ++stalls; }
        now+=dt;
        restore_time(reference);
        if (!cadence.skipped) { bank_a.status=0; sync_lines(); }
        rpc_edges(dt,rate);
        reference=sample_time();
        restore_time(before);
        if (now-audio>=250) audio=now;
        if (i+1<slices && rpc_cadence_skip()) {
            REQUIRE(cadence.skipped<=(legacy ? 2 : 4));
            if (now-cadence.last<=40*cadence.skipped) {
                // In the tested envelope no predicted edge, audio call
                // or link deadline may move even one 200-step slice.
                REQUIRE(!reference.events && reference.pulse==flyback && now<link && audio==out.tick);
                REQUIRE(reference.fields==frame_edges);
            }
            ++skipped;
            continue;
        }
        // A stall can land in a previously admitted group. The next
        // real read must catch up every tick without extra IRQ pulses.
        rpc_audio_tick(&out,now);
        rpc_sync(now);
        compare_time(reference);
        if (now-cadence.last<=40*(cadence.skipped+1)) REQUIRE(audio==out.tick);
        REQUIRE(rpc_last_tick==now);
        REQUIRE((out.dropped+out.written)*125+out.carry==(out.tick-start)*3);
        audio=out.tick;
        rpc_cadence_next(now,link,&out);
        if (now>=link) {
            REQUIRE(!cadence.remaining);
            link=now+2000;
        }
        if (dt>40) REQUIRE(!cadence.remaining);
    }
    probe_running=0;
    const unsigned *g=cadence.stats.groups;
    REQUIRE(g[0]+2*g[1]+3*g[2]+4*g[3]+5*g[4]==slices);
    REQUIRE(g[1]+2*g[2]+3*g[3]+4*g[4]==skipped);
    REQUIRE(skipped>slices/3 && g[0] && g[1] && g[2]);
    if (legacy) REQUIRE(!g[3] && !g[4]);
    else REQUIRE(g[3] && g[4]);
    REQUIRE(cadence.stats.slow==stalls && cadence.stats.peak>(UINT64_C(1)<<33));
    printf("Synthetic 50/60 Hz clock, including injected host stalls. ");
    rpc_cadence_report();
    return slices-skipped;
}

static void test_admission(void)
{
    const uint64_t now=10000;
    for (unsigned i=0;i<3;i++) {
        rpc_profile=&rpc_profiles[(i+1)%3];
        rpc_cadence_start(now);
        REQUIRE(cadence.enabled==(i==2));
    }
    setenv("RISCPC_CADENCE","1",1);
    rpc_cadence_start(now);
    REQUIRE(!cadence.enabled);
    unsetenv("RISCPC_CADENCE");
    rpc_batch.reference=1;
    rpc_cadence_start(now);
    REQUIRE(!cadence.enabled);
    rpc_batch.reference=0;
    rpc_batch.old_burst=1;
    rpc_cadence_start(now);
    REQUIRE(!cadence.enabled);
    rpc_batch.old_burst=0;
    rpc_batch.no_native=1;
    rpc_cadence_start(now);
    REQUIRE(!cadence.enabled);
    rpc_batch.no_native=0;
    rpc_cadence_start(now);
    clocks[0].count=clocks[1].count=300;
    rpc_field_phase=1000;
    flyback=arm.event=0;
    out.tick=now;
    for (unsigned dt=1;dt<=80;dt++) {
        cadence.last=now-dt;
        rpc_cadence_next(now,now+2000,&out);
        REQUIRE(cadence.remaining==(dt<=40 ? 4 : dt<=56 ? 1 : 0));
    }
#define BLOCK(value,bad) do { unsigned old=(value); (value)=(bad); \
        cadence.remaining=2; REQUIRE(!rpc_cadence_skip()); (value)=old; } while (0)
    BLOCK(arm.event,1); BLOCK(arm.event,2); BLOCK(arm.mode,16|IRQ);
    BLOCK(arm.mode,16|FIQ); BLOCK(rpc_batch.trace,1); BLOCK(hdmi_stop,1);
    BLOCK(rpc_hid.nedge,1); BLOCK(rpc_hid.count,1); BLOCK(keyboard.reply_ticks,1); BLOCK(fdc.ticks,1);
    BLOCK(rpc_ide.busy,1); BLOCK(desktop.pending,1);
#undef BLOCK
#define STOP(value,bad) do { uint64_t old=(value); (value)=(bad); \
        cadence.last=now-30; rpc_cadence_next(now,now+2000,&out); \
        REQUIRE(!cadence.remaining); (value)=old; } while (0)
    STOP(out.playing,1); STOP(out.queued,1); STOP(out.retry,1); STOP(out.fade_out,1);
    STOP(out.tick,now-249); STOP(rpc_field_phase,199995);
    STOP(clocks[0].count,95); STOP(clocks[1].count,0);
    flyback=1; STOP(frame_ticks,1999); flyback=0;
#undef STOP
    REQUIRE(!cadence.remaining);
}

// Move each individual deadline across the admission threshold, also
// testing the very last permissible deferred boundary. No timer expiry,
// flyback edge, PCM tick or link poll may fall in a skipped interval.
static void test_deadlines(void)
{
    const uint64_t now=UINT64_C(1)<<35;
    unsigned cases=0;
    for (unsigned n=1;n<=5;n++) {
        for (unsigned age=0;age<250;age++) {
            out.tick=now-age;
            unsigned skip=age<160 ? 1+(159-age)/42 : 0;
            cadence.skipped=n-1;
            cadence.last=now-40*n;
            rpc_cadence_next(now,now+2000,&out);
            REQUIRE(cadence.remaining==skip);
            for (unsigned limit=0;limit<5;limit++) {
                for (unsigned left=0;left<=241;left++) {
                    clocks[0].count=limit==0 ? left : 300;
                    clocks[1].count=limit==1 ? left : 300;
                    rpc_field_phase=limit==2 ? 200000-6*left : 1000;
                    flyback=limit==3;
                    frame_ticks=flyback ? 2000-left : 5000;
                    cadence.last=now-40*n;
                    cadence.skipped=n-1;
                    rpc_cadence_next(now,now+(limit==4 ? left : 2000),&out);
                    unsigned room=left+(limit<2);
                    unsigned expected=skip;
                    if (room<=48*(skip+1)) expected=skip && room>96;
                    REQUIRE(cadence.remaining==expected);
                    ++cases;
                    if (cadence.remaining) {
                        REQUIRE(age+90+42*(cadence.remaining-1)<250);
                        REQUIRE(48*(cadence.remaining+1)<room);
                    }
                }
            }
        }
    }
    printf("PASS: %u grouped timer, flyback, audio and host deadline combinations\n",cases);
}

static void test_io(void)
{
    // Trigger a due T0 on the first IOMD read after a deferred check.
    cadence.remaining=4;
    for (unsigned i=0;i<4;i++) REQUIRE(rpc_cadence_skip());
    bank_a.mask=IOMD_IRQA_TIMER_0; bank_a.status=0;
    clocks[0]=(struct countdown){19999,0,0,0};
    rpc_last_tick=rpc_now()-2;
    REQUIRE(io_access(0x03200014,0,0)&IOMD_IRQA_TIMER_0);
    REQUIRE(!rpc_cadence_skip() && cadence.stats.catchups==1);
    io_access(0x03200014,1,IOMD_IRQA_TIMER_0);
    REQUIRE(cadence.stats.catchups==1);
    cadence.io=0;
    rpc_last_tick=rpc_now()-2;
    io_access(0x0320004c,1,0);
    REQUIRE(cadence.stats.catchups==1 && clocks[0].count==clocks[0].snapshot && cadence.io);
    cadence.io=0;
    video_write(0x03400000,0x84000280);
    REQUIRE(cadence.stats.catchups==2 && cadence.io);
}

int main(void)
{
    unsetenv("RISCPC_CADENCE");
    rpc_input_reset();
    rpc_batch.trace=0;
    rpc_realtime=rpc_pcm_live=1;
    arm.mode=16|SUPERVISOR;
    test_admission();
    test_deadlines();
    test_io();
    for (unsigned rate=5;rate<=6;rate++) {
        unsigned prior=simulate_cadence(rate,1);
        unsigned updated=simulate_cadence(rate,0);
        REQUIRE(updated<prior);
        printf("Synthetic %u Hz host polls old=%u new=%u\n",10*rate,prior,updated);
    }
    puts("PASS: 524288 cadence slices, 50/60 Hz, PCM, IRQ, IOMD, VIDC, input and host stalls");
    return 0;
}
