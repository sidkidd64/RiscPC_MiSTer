// SPDX-License-Identifier: GPL-2.0-only
// Test real handler delivery, linker ranges, phase boundaries and full
// guest execution. QEMU timing and samples are not a board measurement.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(x) do { if (!(x)) fatal("Sampling check failed line %d\n",__LINE__); } while (0)
int main(void)
{
    puts("Synthetic timer fixture with injected ticks and window counts");
    struct rpc_window w={0};
    struct hdmi_port p={.width=640,.height=480,.bpp=8,.acknowledgements=1};
    rpc_realtime=wimp_init=wimp_poll=1;
    unsetenv("RISCPC_PROFILE");
    rpc_measure(&w,&p,10);
    rpc_measure(&w,&p,15009);
    REQUIRE(!probe_running && w.ms==10);
    rpc_measure(&w,&p,15010);
    REQUIRE(probe_running && w.phase==1 && w.ms==15010);
    REQUIRE(!probe_begin());
    for (unsigned i=0;i<111;++i) REQUIRE(!raise(SIGPROF));
    REQUIRE(PROBE_READ(probe_hits[P_HOST])>=111);
    PROBE_WRITE(probe_guest,1);
    REQUIRE(probe_group((uintptr_t)__start_rpc_decode)==P_DECODE);
    REQUIRE(probe_group((uintptr_t)__stop_rpc_decode)!=P_DECODE);
#if defined(__arm__) && !defined(RPC_DISABLE_NATIVE)
    REQUIRE(probe_group((uintptr_t)__start_rpc_dispatch)==P_NATIVE);
    REQUIRE(probe_group((uintptr_t)__start_rpc_links)==P_CHAIN);
    REQUIRE(probe_group((uintptr_t)__start_rpc_build)==P_BUILD);
#endif
    REQUIRE(!rpc_benchmark());
#if defined(__arm__) && !defined(RPC_DISABLE_NATIVE)
    REQUIRE(rpc_probe_base && rpc_batch.translated);
    unsigned marked=0;
    for (unsigned i=0;i<RPC_PROBE_BYTES/4;i++) {
        unsigned kind=probe_group(rpc_probe_base+(i*4));
        int check=rpc_probe_grants[i>>4]&(1u<<(i&15));
        REQUIRE(kind==(check ? P_GRANT : P_BODY));
        marked+=!!check;
    }
    REQUIRE(marked && probe_group(rpc_probe_base+RPC_PROBE_BYTES)==P_CPU);
#endif
    PROBE_WRITE(probe_guest,0);
    p.acknowledgements+=1200;
    rpc_measure(&w,&p,35009);
    REQUIRE(probe_running);
    rpc_measure(&w,&p,35010);
    REQUIRE(!probe_running && !rpc_probe.active && w.ms==35010 && w.phase==2);
    struct itimerval timer;
    REQUIRE(!getitimer(ITIMER_PROF,&timer) && !timer.it_value.tv_sec && !timer.it_value.tv_usec);
    for (unsigned i=1;i<=3;++i) {
        rpc_batch.completed+=123456800;
        p.acknowledgements+=1800;
        rpc_measure(&w,&p,35010+i*30000);
        REQUIRE(!probe_running && w.ms==35010+i*30000);
    }
    puts("PASS: sampling delivery, instruction ranges, 20 s isolation and three clean windows");
    return 0;
}
