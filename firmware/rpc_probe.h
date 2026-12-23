// SPDX-License-Identifier: GPL-2.0-only
// One Linux CPU-time sampling pass, outside all scored windows. No guest
// memory reads, logging, locks, syscalls or allocation in the signal handler.
// Single-threaded desktop child only. SIGPROF masks itself during delivery.
#include <sys/time.h>
#include <sys/ucontext.h>

enum { P_GRANT, P_BODY, P_CHAIN, P_NATIVE, P_DECODE, P_BUILD, P_CPU, P_HOST, P_COUNT };
static unsigned probe_hits[P_COUNT], probe_guest;
static int probe_running;
_Static_assert(__atomic_always_lock_free(sizeof(unsigned),0), "signal-safe counters");
#define PROBE_READ(v) __atomic_load_n(&(v),__ATOMIC_RELAXED)
#define PROBE_WRITE(v,n) __atomic_store_n(&(v),(n),__ATOMIC_RELAXED)

// The measured functions use 'used' as well as a named section. Even
// standalone video tests which never run the CPU may retain the signal
// handler under LTO. Their linker must still see these section bounds.
// Linker-defined bounds include only the out-of-line functions. Calls
// into support code count as cpu_other, or host outside arm_exec.
#define PROBE_RANGE(key) \
    extern const char __start_##key[], __stop_##key[]
#define PROBE_IN(key) (ip>=(uintptr_t)__start_##key && ip<(uintptr_t)__stop_##key)
PROBE_RANGE(rpc_decode);
#if defined(__arm__) && !defined(RPC_DISABLE_NATIVE)
PROBE_RANGE(rpc_dispatch);
PROBE_RANGE(rpc_links);
PROBE_RANGE(rpc_build);
#endif

static inline unsigned probe_group(uintptr_t ip)
{
    if (!PROBE_READ(probe_guest)) return P_HOST;
#if defined(__arm__) && !defined(RPC_DISABLE_NATIVE)
    uintptr_t base=PROBE_READ(rpc_probe_base);
    uintptr_t offset=ip-base;
    if (base && offset<RPC_PROBE_BYTES) {
        unsigned mask=PROBE_READ(rpc_probe_grants[offset>>6]);
        return mask&(1u<<((offset>>2)&15)) ? P_GRANT : P_BODY;
    }
    if (PROBE_IN(rpc_links)) return P_CHAIN;
    if (PROBE_IN(rpc_dispatch)) return P_NATIVE;
    if (PROBE_IN(rpc_build)) return P_BUILD;
#endif
    if (PROBE_IN(rpc_decode)) return P_DECODE;
    return P_CPU;
}

static void probe_sample(int sig,siginfo_t *info,void *context)
{
    (void)sig; (void)info;
    const ucontext_t *uc=context;
#if defined(__arm__)
    uintptr_t ip=uc->uc_mcontext.arm_pc;
#elif defined(__x86_64__) && defined(__linux__)
    uintptr_t ip=uc->uc_mcontext.gregs[16]; // Linux REG_RIP
#else
    (void)uc;
    uintptr_t ip=0;
#endif
    unsigned group=probe_group(ip);
    PROBE_WRITE(probe_hits[group],PROBE_READ(probe_hits[group])+1u);
}

// Do not take over a timer, blocked signal or handler owned by another user.
static int probe_begin(void)
{
    struct sigaction action={.sa_sigaction=probe_sample,.sa_flags=SA_SIGINFO|SA_RESTART}, old;
    struct itimerval timer;
    sigset_t mask;
    if (probe_running || getitimer(ITIMER_PROF,&timer) ||
        timer.it_value.tv_sec || timer.it_value.tv_usec ||
        sigprocmask(SIG_BLOCK,NULL,&mask) || sigismember(&mask,SIGPROF) ||
        sigaction(SIGPROF,NULL,&old) || old.sa_handler!=SIG_DFL) return 0;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGPROF,&action,NULL)) return 0;
    for (unsigned i=0;i<P_COUNT;++i) PROBE_WRITE(probe_hits[i],0);
    memset(&rpc_probe,0,sizeof rpc_probe);
    timer.it_value=timer.it_interval=(struct timeval){.tv_usec=3701};
    if (setitimer(ITIMER_PROF,&timer,NULL)) {
        sigaction(SIGPROF,&old,NULL);
        return 0;
    }
    probe_running=rpc_probe.active=1;
    return 1;
}

// This child runs one desktop only. Ignore any final pending tick after
// disarming. A missed timer or too few samples never aborts a guest.
static void probe_finish(unsigned long long ms,unsigned polls,unsigned input,int complete)
{
    if (!probe_running) return;
    const struct itimerval off={0};
    int failed=setitimer(ITIMER_PROF,&off,NULL);
    signal(SIGPROF,SIG_IGN);
    rpc_probe.active=probe_running=0;
    unsigned count[P_COUNT],total=0;
    for (unsigned i=0;i<P_COUNT;++i) total+=(count[i]=PROBE_READ(probe_hits[i]));
    printf("CPU profile ms=%llu samples=%u polls=%u input=%u complete=%u quiet=%u\n",
           ms,total,polls,input,!!complete,complete && !polls && !input && total>=100 && !failed);
    if (failed || total<100) { puts("CPU profile insufficient samples"); return; }
    static const char *const names[P_COUNT]={
        "jit_grant","jit_body","chain","dispatch","decoded","compile","cpu_other","host"
    };
    printf("CPU samples");
    for (unsigned i=0;i<P_COUNT;++i) printf(" %s=%u",names[i],count[i]);
    printf("\nCPU share");
    for (unsigned i=0;i<P_COUNT;++i) printf(" %s=%.1f%%",names[i],100.0*count[i]/total);
    puts("");
    for (unsigned i=0;i<3;++i) {
        const unsigned *p=rpc_probe.exit[i];
        printf("CPU exits %s SWI=%u PSR=%u ret=%u load=%u store=%u multi=%u other=%u unknown=%u\n",
               i==0?"guard":i==1?"planned":"deferred",p[0],p[1],p[2],p[3],p[4],p[5],p[6],p[7]);
    }
}
#undef PROBE_IN
#undef PROBE_RANGE
