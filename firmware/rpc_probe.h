// SPDX-License-Identifier: GPL-2.0-only
// Linux CPU-time sampling outside scored desktop windows. No guest
// memory reads, logging, locks, syscalls or allocation in the signal handler.
// Single-threaded desktop child only. SIGPROF masks itself during delivery.
#include <sys/time.h>
#include <sys/ucontext.h>

// Every tick increments one leaf only. The first eight columns retain
// their v60 totals after the detail counts are folded back at the end.
enum { P_GRANT, P_BODY, P_CHAIN, P_NATIVE, P_DECODE, P_BUILD, P_CPU, P_HOST,
       P_BASE_COUNT, P_SNAPSHOT=P_BASE_COUNT,
       P_SCALAR, P_TRAP, P_MEMORY, P_MMIO, P_BOUNDARY, P_EXIT_PROBE,
       P_CLOCK, P_AUDIO, P_SYNC, P_LINK, P_VIDEO, P_COUNT };
static unsigned probe_hits[P_COUNT], probe_phase=P_HOST;
enum { PROBE_DESKTOP=1, PROBE_SCENE78=2 };
static int probe_running;
_Static_assert(__atomic_always_lock_free(sizeof(unsigned),0), "signal-safe counters");
#define PROBE_READ(v) __atomic_load_n(&(v),__ATOMIC_RELAXED)
#define PROBE_WRITE(v,n) __atomic_store_n(&(v),(n),__ATOMIC_RELAXED)

// Coarse markers only in the desktop loop. The guest instruction path
// uses the interrupted PC directly. No per-instruction writes or clocks.
static inline void probe_mark(unsigned group)
{
    if (__builtin_expect(probe_running,0)) PROBE_WRITE(probe_phase,group);
}

// The measured functions use 'used' as well as a named section. Even
// standalone video tests which never run the CPU may retain the signal
// handler under LTO. Their linker must still see these section bounds.
// Linker-defined bounds cover out-of-line functions. Other guest support
// calls count as cpu_other. Host phases include all nested helpers.
#define PROBE_RANGE(key) \
    extern const char __start_##key[], __stop_##key[]
#define PROBE_IN(key) (ip>=(uintptr_t)__start_##key && ip<(uintptr_t)__stop_##key)
PROBE_RANGE(rpc_decode);
PROBE_RANGE(rpc_scalar_pc);
PROBE_RANGE(rpc_trap_pc);
PROBE_RANGE(rpc_memory_pc);
PROBE_RANGE(rpc_mmio_pc);
PROBE_RANGE(rpc_boundary_pc);
#if defined(__arm__) && !defined(RPC_DISABLE_NATIVE)
PROBE_RANGE(rpc_dispatch);
PROBE_RANGE(rpc_links);
PROBE_RANGE(rpc_build);
PROBE_RANGE(rpc_exit_probe);
extern const char rpc_snapshot_begin[], rpc_snapshot_end[];
#endif

static inline unsigned probe_group(uintptr_t ip)
{
    unsigned phase=PROBE_READ(probe_phase);
    if (phase!=P_CPU) return phase;
#if defined(__arm__) && !defined(RPC_DISABLE_NATIVE)
    uintptr_t base=PROBE_READ(rpc_probe_base);
    uintptr_t offset=ip-base;
    if (base && offset<RPC_PROBE_BYTES) {
        unsigned mask=PROBE_READ(rpc_probe_grants[offset>>6]);
        return mask&(1u<<((offset>>2)&15)) ? P_GRANT : P_BODY;
    }
    if (PROBE_IN(rpc_links)) {
        if (ip>=(uintptr_t)rpc_snapshot_begin && ip<(uintptr_t)rpc_snapshot_end)
            return P_SNAPSHOT;
        return P_CHAIN;
    }
    if (PROBE_IN(rpc_exit_probe)) return P_EXIT_PROBE;
    if (PROBE_IN(rpc_dispatch)) return P_NATIVE;
    if (PROBE_IN(rpc_build)) return P_BUILD;
#endif
    if (PROBE_IN(rpc_decode)) return P_DECODE;
    if (PROBE_IN(rpc_scalar_pc)) return P_SCALAR;
    if (PROBE_IN(rpc_trap_pc)) return P_TRAP;
    if (PROBE_IN(rpc_memory_pc)) return P_MEMORY;
    if (PROBE_IN(rpc_mmio_pc)) return P_MMIO;
    if (PROBE_IN(rpc_boundary_pc)) return P_BOUNDARY;
    return P_CPU;
}

// In the A32 snapshot range r1 and r3 hold the validated fetch grant,
// and r4 holds the pipelined PC. Save only inert values. No dereference
// or memory lookup is allowed in the handler. Ignore samples beyond the
// cap; the pass runs just once, before the first scored desktop window.
enum { REWATCH_SAMPLES=512, REWATCH_MIN=4, REWATCH_MAX=48 };
static struct { uint32_t key; uintptr_t backing; } probe_targets[REWATCH_SAMPLES];
static inline void probe_target(unsigned index,uint32_t tag,uint32_t r15,uintptr_t backing)
{
    if (index>=REWATCH_SAMPLES) return;
    PROBE_WRITE(probe_targets[index].key,tag|((r15-8)&1020u));
    PROBE_WRITE(probe_targets[index].backing,backing);
}

// A hot chain can run for the whole profile and still lose its direct
// fetch slot to an IRQ just before profiling stops. In that case repeat
// the permission check for the original bank without changing memmode,
// filling a grant, touching a device or delivering a guest exception.
// A watch covers physical bytes only. All later entries still require
// a current fetch grant and the exact backing before they can execute.
static struct {
    unsigned cached, walked, denied, remapped, table, vram, other, skipped;
} probe_map;
static inline const uint32_t *probe_backing(uint32_t key,uintptr_t backing)
{
    if (!watch_ram || rpc_stream_active || rpc_batch.done || !(key&2u) || !main_ram) {
        ++probe_map.skipped;
        return NULL;
    }
    unsigned bank=key&1u;
    unsigned index=rpc_entry(key,0)-mappings[0];
    const struct mapping *m=&grants[bank][0][index];
    uint32_t va=key&~1023u,pa;
    if (m->tag==(va|2u|bank)) {
        if ((uintptr_t)m->base!=backing) { ++probe_map.remapped; return NULL; }
        pa=mapped_pa[bank][0][index];
        ++probe_map.cached;
    } else {
        pa=physical_access(va,PEEK,bank);
        ++probe_map.walked;
    }
    if (pa==UINT32_MAX) { ++probe_map.denied; return NULL; }
    if (pa-VRAM<16*MIB) { ++probe_map.vram; return NULL; }
    uint32_t offset=pa-RAM;
    if (offset>=rpc_ram_bytes || (offset&1023)) { ++probe_map.other; return NULL; }
    const uint32_t *base=main_ram+offset/4;
    if ((uintptr_t)base!=backing) { ++probe_map.remapped; return NULL; }
    if (table_used[offset>>10]) { ++probe_map.table; return NULL; }
    return base;
}

static unsigned probe_rewatch(unsigned samples)
{
    const char *setting=getenv("RISCPC_REWATCH");
    int enable=!setting || !strcmp(setting,"1");
    unsigned n=samples<REWATCH_SAMPLES ? samples : REWATCH_SAMPLES;
    unsigned hot=0, matched=0, live=0, best=0;
    uint32_t top=0;
    memset(&probe_map,0,sizeof probe_map);
    struct candidate { unsigned key,hits; const uint32_t *base; };
    struct candidate ordered[REWATCH_SAMPLES/REWATCH_MIN];
    // At most 512 observations and 48 new watches. Group only exact
    // PC, permission and backing matches. The table is private to this
    // profiling pass and SIGPROF has already been disarmed.
    for (unsigned i=0;i<n;i++) {
        uint32_t key=PROBE_READ(probe_targets[i].key);
        if (!key) continue;
        uintptr_t backing=PROBE_READ(probe_targets[i].backing);
        unsigned hits=1;
        for (unsigned j=i+1;j<n;j++)
            if (PROBE_READ(probe_targets[j].key)==key &&
                PROBE_READ(probe_targets[j].backing)==backing) {
                ++hits;
                PROBE_WRITE(probe_targets[j].key,0);
            }
        if (hits>best) { best=hits; top=key&~3u; }
        if (hits<REWATCH_MIN) continue;
        ++hot;
        const uint32_t *base=probe_backing(key,backing);
        if (!base) continue;
        // Each candidate consumed at least REWATCH_MIN unique samples.
        // Prioritise by observed cost, not by the first time a PC ran.
        unsigned pos=live++;
        while (pos && ordered[pos-1].hits<hits) {
            ordered[pos]=ordered[pos-1];
            --pos;
        }
        ordered[pos]=(struct candidate){key,hits,base};
    }
    unsigned covered=0;
    for (unsigned i=0;i<live && matched<REWATCH_MAX;i++) {
        struct candidate c=ordered[i];
        if (rpc_rewatch_destination(c.key&~3u,c.base,enable)) {
            ++matched;
            covered+=c.hits;
        }
    }
    printf("CPU rewatch enabled=%u samples=%u hot=%u live=%u matched=%u armed=%u "
           "top_pc=%08x top_hits=%u\n",
           enable,n,hot,live,matched,enable ? matched : 0,top,best);
    printf("CPU recheck cached=%u walked=%u denied=%u remapped=%u table=%u "
           "vram=%u other=%u skipped=%u covered_samples=%u\n",
           probe_map.cached,probe_map.walked,probe_map.denied,probe_map.remapped,
           probe_map.table,probe_map.vram,probe_map.other,probe_map.skipped,covered);
    return enable ? matched : 0;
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
    unsigned hits=PROBE_READ(probe_hits[group]);
#if defined(__arm__) && !defined(RPC_DISABLE_NATIVE)
    if (group==P_SNAPSHOT && PROBE_READ(probe_running)==PROBE_DESKTOP)
        probe_target(hits,uc->uc_mcontext.arm_r3,uc->uc_mcontext.arm_r4,
                     uc->uc_mcontext.arm_r1);
#endif
    PROBE_WRITE(probe_hits[group],hits+1u);
}

// Do not take over a timer, blocked signal or handler owned by another user.
static int probe_start(int mode)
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
    PROBE_WRITE(probe_phase,P_HOST);
    timer.it_value=timer.it_interval=(struct timeval){.tv_usec=3701};
    if (setitimer(ITIMER_PROF,&timer,NULL)) {
        sigaction(SIGPROF,&old,NULL);
        return 0;
    }
    PROBE_WRITE(probe_running,mode);
    return 1;
}

// Separate baselines let the 20 s scene sample overlap the full
// stream. Never mix guest work before the chosen boundary into a rate.
static struct { struct rpc_count79 mark; unsigned long long start; } rpc_span79[3];
static struct rpc_trace_stats80 rpc_mark80[3];
#ifdef RPC_V81
#include "rpc_exits81.h"
#endif
static void rpc_count79_begin(unsigned i)
{
#ifdef RPC_V81
    rpc_open81(i);
#endif
    rpc_mark80[i]=rpc_trace80;
    if (!rpc_profile79) return;
    rpc_span79[i].mark=rpc_counts79;
    rpc_span79[i].start=steps;
}
static void rpc_count79_end(unsigned i,unsigned valid)
{
#ifdef RPC_HOT80
#define DELTA80(field) (rpc_trace80.field-rpc_mark80[i].field)
    printf("Trace80 scope=%s valid=%u samples=%u edges=%u candidates=%u cross=%u "
           "untrusted=%u full=%u rebuild=%u direct=%u indirect=%u profile=%u hit=%u miss=%u\n",
           i==0 ? "desktop" : i==1 ? "scene" : "stream",!!valid,
           DELTA80(samples),DELTA80(edges),DELTA80(candidates),DELTA80(cross),
           DELTA80(untrusted),DELTA80(full),DELTA80(rebuild),DELTA80(direct),
           DELTA80(indirect),rpc_profile80,DELTA80(hit),DELTA80(miss));
#undef DELTA80
#endif
#ifdef RPC_V81
    rpc_close81(i,valid);
#endif
    if (!rpc_profile79) return;
    const struct rpc_count79 a=rpc_counts79, b=rpc_span79[i].mark;
    unsigned long long guest=steps-rpc_span79[i].start;
    unsigned long long entries=a.entries-b.entries, fall=a.fall-b.fall;
    unsigned long long laps=a.laps-b.laps, words=a.words-b.words;
    printf("Meter79 scope=%s valid=%u guest=%llu entries=%llu laps=%llu words=%llu "
           "budget=%llu fall=%llu target_miss=%llu read_miss=%llu\n",
           i==0 ? "desktop" : i==1 ? "scene" : "stream",
           !!valid && guest && words<=guest && laps<=words && entries<=laps && fall<=entries,
           guest,entries,laps,words,entries-fall,fall,a.targets-b.targets,a.reads-b.reads);
}

// Only the desktop pass enables CPU-side exit accounting and rewatch.
// The optional scene pass uses the interrupted host PC and phase alone.
static int probe_begin(void)
{
    if (!probe_start(PROBE_DESKTOP)) return 0;
    memset(&rpc_probe,0,sizeof rpc_probe);
    rpc_probe.kept_start=rpc_batch.watch_kept;
    rpc_probe.restore_start=rpc_batch.restore_guards;
    rpc_probe.rearm_start=rpc_batch.rearmed;
    rpc_probe.loads_start=rpc_batch.direct_loads;
    rpc_probe.ldm_start=rpc_batch.direct_ldm;
    rpc_probe.deferred_start=rpc_batch.direct_deferred;
    rpc_probe.conditional_start=rpc_batch.conditional_swi;
    rpc_probe.control_start=rpc_batch.direct_control;
    rpc_probe.partial_start=rpc_batch.partial;
    rpc_probe.partial_steps_start=rpc_batch.partial_steps;
    rpc_count79_begin(0);
    rpc_probe.active=1;
    return 1;
}

static const char *const probe_names[P_COUNT]={
    "jit_grant","jit_body","chain","dispatch","decoded","compile","cpu_other","host",
    "snapshot","scalar","trap","memory","mmio","boundary","exit_probe",
    "clock_read","audio","sync","link","video"
};
static void probe_totals(const unsigned *hits,unsigned *summary)
{
    memcpy(summary,hits,P_BASE_COUNT*sizeof(*hits));
    summary[P_CHAIN]+=hits[P_SNAPSHOT];
    for (unsigned i=P_SCALAR;i<P_CLOCK;++i) summary[P_CPU]+=hits[i];
    for (unsigned i=P_CLOCK;i<P_COUNT;++i) summary[P_HOST]+=hits[i];
}

// Detail lines partition one summary column. Percentages always refer
// to the same full set of samples, including the parent residual.
static void probe_detail(const unsigned *hits,unsigned total,unsigned group,
                         unsigned first,unsigned end)
{
    printf("CPU detail %s",probe_names[group]);
    for (unsigned i=first;i<end;++i) printf(" %s=%u",probe_names[i],hits[i]);
    printf(" rest=%u\nCPU percent %s",hits[group],probe_names[group]);
    for (unsigned i=first;i<end;++i)
        printf(" %s=%.1f%%",probe_names[i],100.0*hits[i]/total);
    printf(" rest=%.1f%%\n",100.0*hits[group]/total);
}

// Discard any final pending tick before returning SIGPROF to the default
// disposition accepted by probe_start. Never rearm a failed timer.
static int probe_stop(unsigned *count,unsigned *total)
{
    const struct itimerval off={0};
    int failed=setitimer(ITIMER_PROF,&off,NULL);
    if (signal(SIGPROF,SIG_IGN)==SIG_ERR) failed=1;
    if (!failed && signal(SIGPROF,SIG_DFL)==SIG_ERR) failed=1;
    PROBE_WRITE(probe_running,0);
    *total=0;
    for (unsigned i=0;i<P_COUNT;++i) *total+=(count[i]=PROBE_READ(probe_hits[i]));
    return failed;
}

static void probe_finish(unsigned long long ms,unsigned polls,unsigned input,int complete)
{
    if (probe_running!=PROBE_DESKTOP) return;
    unsigned count[P_COUNT],total;
    int failed=probe_stop(count,&total);
    rpc_probe.active=0;
    rpc_count79_end(0,complete && !polls && !input && total>=100 && !failed);
    printf("CPU profile ms=%llu samples=%u polls=%u input=%u complete=%u quiet=%u\n",
           ms,total,polls,input,!!complete,complete && !polls && !input && total>=100 && !failed);
    if (failed || total<100) { puts("CPU profile insufficient samples"); return; }
    if (complete && !polls && !input && !rpc_stream_active && watch_ram &&
        !rpc_batch.reference && !rpc_batch.no_native && !rpc_batch.old_burst)
        probe_rewatch(count[P_SNAPSHOT]);
    unsigned summary[P_BASE_COUNT];
    probe_totals(count,summary);
    printf("CPU samples");
    for (unsigned i=0;i<P_BASE_COUNT;++i) printf(" %s=%u",probe_names[i],summary[i]);
    printf("\nCPU share");
    for (unsigned i=0;i<P_BASE_COUNT;++i)
        printf(" %s=%.1f%%",probe_names[i],100.0*summary[i]/total);
    puts("");
    probe_detail(count,total,P_CHAIN,P_SNAPSHOT,P_SCALAR);
    probe_detail(count,total,P_CPU,P_SCALAR,P_CLOCK);
    probe_detail(count,total,P_HOST,P_CLOCK,P_COUNT);
    printf("CPU budget chain_zero=%u chain_one=%u chain_many=%u chain_sum=%u "
           "dispatch_short=%u dispatch_sum=%u rearmed=%u\n",
           rpc_probe.remaining[0],rpc_probe.remaining[1],rpc_probe.remaining[2],
           rpc_probe.chain_sum,rpc_probe.dispatch_short,rpc_probe.dispatch_sum,
           rpc_batch.rearmed-rpc_probe.rearm_start);
    printf("CPU bridge loads=%u ldm=%u deferred=%u control=%u conditional_swi=%u\n",
           rpc_batch.direct_loads-rpc_probe.loads_start,
           rpc_batch.direct_ldm-rpc_probe.ldm_start,
           rpc_batch.direct_deferred-rpc_probe.deferred_start,
           rpc_batch.direct_control-rpc_probe.control_start,
           rpc_batch.conditional_swi-rpc_probe.conditional_start);
    printf("CPU reuse kept=%u restore=%u read_fill=%u read_conflict=%u read_io=%u\n",
           rpc_batch.watch_kept-rpc_probe.kept_start,
           rpc_batch.restore_guards-rpc_probe.restore_start,
           rpc_probe.read_fill,rpc_probe.read_conflict,rpc_probe.read_io);
    // A32 hits are intentionally not instrumented on the hot path.
    printf("CPU read_way fallback_hits=%u evictions=%u\n",
           rpc_probe.read_second,rpc_probe.read_replace);
    printf("CPU partial completed=%u steps=%u\n",
           rpc_batch.partial-rpc_probe.partial_start,
           rpc_batch.partial_steps-rpc_probe.partial_steps_start);
    for (unsigned i=0;i<3;++i) {
        const unsigned *p=rpc_probe.exit[i];
        printf("CPU exits %s SWI=%u PSR=%u ret=%u load=%u store=%u multi=%u other=%u unknown=%u\n",
               i==0?"guard":i==1?"planned":"deferred",p[0],p[1],p[2],p[3],p[4],p[5],p[6],p[7]);
    }
}
#undef PROBE_IN
#undef PROBE_RANGE
