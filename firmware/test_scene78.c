// SPDX-License-Identifier: GPL-2.0-only
// Deterministic timestamps with real signal delivery. This is a profiler
// lifecycle check, not a measurement of the guest or of QEMU speed.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>

static void stopped(void)
{
    struct itimerval timer;
    struct sigaction action;
    assert(!probe_running && !rpc_probe.active);
    assert(!getitimer(ITIMER_PROF,&timer) && !timer.it_value.tv_sec && !timer.it_value.tv_usec);
    assert(!sigaction(SIGPROF,NULL,&action) && action.sa_handler==SIG_DFL);
}

static void ticks(unsigned n)
{
    for (unsigned i=0;i<n;++i) {
        probe_mark(P_CLOCK+i%(P_COUNT-P_CLOCK));
        assert(!raise(SIGPROF));
    }
    probe_mark(P_HOST);
}

static void scene78_trial(unsigned abort_mode)
{
    struct rpc_scene78 sample={.state=SCENE78_ARMED},off={0};
    struct rpc_scene75 scene={0};
    struct rpc_window w={.phase=2};
    struct hdmi_port p={.width=320,.height=480,.bpp=16,.transport=VIDC16_MODE,
                        .acknowledgements=3};
    uint64_t start=UINT32_MAX-9000ull;
    rpc_probe.read_fill=317;
    probe_map.denied=53;
    rpc_stream_active=1;
    rpc_scene75_update(&p,&scene,start-30000,0,1);
    rpc_scene78_update(&sample,&p,&scene,start-30000,1);
    assert(!probe_running && sample.state==SCENE78_ARMED);
    rpc_scene75_update(&p,&scene,start,200,1);
    rpc_scene78_update(&off,&p,&scene,start,1);
    assert(!probe_running && off.state==SCENE78_OFF);
    p.transport=VGA_MODE;
    rpc_scene78_update(&sample,&p,&scene,start,1);
    assert(!probe_running && sample.state==SCENE78_ARMED);
    p.transport=VIDC16_MODE;
    rpc_scene78_update(&sample,&p,&scene,start,1);
    assert(probe_running==PROBE_SCENE78 && sample.state==SCENE78_SAMPLING);
    assert(!rpc_probe.active && !probe_begin());
    ticks(120);
    for (unsigned i=P_CLOCK;i<P_COUNT;++i) assert(PROBE_READ(probe_hits[i])>=24);
#if defined(__arm__) && !defined(RPC_DISABLE_NATIVE)
    // A snapshot tick contributes to chain time but must never add
    // candidates for the desktop's opportunistic RAM rewatch pass.
    ucontext_t uc={0};
    uc.uc_mcontext.arm_pc=(uintptr_t)rpc_snapshot_begin;
    uc.uc_mcontext.arm_r3=0x4562;
    PROBE_WRITE(probe_targets[0].key,19);
    probe_mark(P_CPU);
    probe_sample(SIGPROF,NULL,&uc);
    assert(PROBE_READ(probe_targets[0].key)==19 && PROBE_READ(probe_hits[P_SNAPSHOT])==1);
    probe_mark(P_HOST);
#endif
    rpc_measure(&w,&p,start+500);
    rpc_scene78_update(&sample,&p,&scene,start+19999,1);
    assert(probe_running==PROBE_SCENE78 && !w.ms);
    p.acknowledgements+=1200;
    if (abort_mode==1) p.width=640;
    if (abort_mode==2) rpc_stream_active=0;
    if (abort_mode==3) p.detached=1;
    if (abort_mode==4) hdmi_stop=1;
    if (abort_mode==5) p.acknowledgements=sample.ack;
    uint64_t stop_at=start+(abort_mode && abort_mode!=5 ? 19999 : 20000);
    rpc_scene78_update(&sample,&p,&scene,stop_at,2);
    hdmi_stop=0;
    stopped();
    assert(sample.state==SCENE78_OFF && rpc_probe.read_fill==317 && probe_map.denied==53);
    rpc_stream_active=1;
    p.width=320;
    p.detached=0;
    rpc_scene78_update(&sample,&p,&scene,scene.first,2);
    stopped();
    rpc_stream_active=0;
}

int main(void)
{
    unsetenv("RISCPC_PROFILE78");
    assert(!rpc_scene78_requested());
    setenv("RISCPC_PROFILE78","01",1);
    assert(!rpc_scene78_requested());
    setenv("RISCPC_PROFILE78","1",1);
    assert(rpc_scene78_requested());
    // An external owner, including a deliberate SIG_IGN, must be respected.
    assert(signal(SIGPROF,SIG_IGN)==SIG_DFL);
    assert(!probe_start(PROBE_SCENE78));
    assert(signal(SIGPROF,SIG_DFL)==SIG_IGN);
    assert(probe_begin());
    ticks(110);
    probe_finish(20000,0,0,1);
    stopped();
    rpc_realtime=wimp_init=wimp_poll=1;
    for (unsigned i=0;i<6;i++) scene78_trial(i);
    // A stream before the desktop pass must allow it to run later.
    assert(probe_begin() && rpc_probe.active);
    probe_finish(50,0,0,0);
    stopped();
#ifdef RPC_LOOPS78
    assert(!rpc_jit78_report(0));
    rpc_loops78=2;
    assert(rpc_jit78_report(0) && !rpc_jit78_report(0));
    rpc_loads78=1;
    for (unsigned i=0;i<9;i++) assert(!rpc_jit78_report(1));
    assert(rpc_jit78_report(1) && !rpc_jit78_report(0));
    rpc_branches78=4;
    assert(rpc_jit78_report(0) && !rpc_jit78_report(0));
    assert(rpc_loops78==2 && rpc_loads78==1 && rpc_branches78==4);
#endif
    puts("PASS: Scene78 opt-in, first signal, 20 s wrap, mode/stream/stop, ACK, independent desktop sampling");
    return 0;
}
