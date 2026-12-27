// SPDX-License-Identifier: GPL-2.0-only
// One native chain returning to C is one event, even if a direct handler
// resumes immediately. Training votes, linked hops and interpreter entries
// have different denominators. No fetch, MMU lookup or code pointer here.
enum rpc_reason81 { EXIT_SHORT81, EXIT_BUDGET81, EXIT_COLD81, EXIT_HANDOFF81, EXIT_STORE81, EXIT_LOAD81,
                    EXIT_SWI81, EXIT_RESTORE81, EXIT_GUARD81, EXIT_LINK81, EXIT_REASONS81 };
#ifdef RPC_V83
#include "rpc_budget83.h"
#endif
static struct rpc_totals81 {
    unsigned long long count[EXIT_REASONS81], tiny, empty;
#ifdef RPC_V83
    struct rpc_budget83 budget;
#ifdef RPC_V86
    unsigned long long exact86,cuts5to7,cuts9to11;
#endif
#endif
#ifdef RPC_V82
    unsigned long long short_words, cuts12, cuts16, extended;
#endif
} rpc_exits81;
static struct rpc_span81 {
    struct rpc_totals81 base;
#ifdef RPC_V84
    unsigned calls84,joins84,flags84;
#ifdef RPC_V86
    unsigned sample86,first86,compact86,extra86;
#endif
#ifdef RPC_V85
    unsigned carry85,flags85,reuse85,avoid85,pool85,rebuilt85,probes85,hits85,exact85;
#endif
    struct rpc_tail84 tail84;
#endif
#ifdef RPC_V83
    unsigned vector83,resume83,status83;
#endif
    unsigned wide,indexed,kept,busy,revoked,returns[6],samples,bad_length;
    struct rpc_slot81 { uint32_t pc; unsigned n; } slot[512];
#ifdef RPC_V82
    struct rpc_slot81 planned;
    unsigned planned_samples;
#endif
} rpc_spans81[3];
unsigned rpc_exitmask81;
static unsigned rpc_rng81=0x143d529bu;
#ifdef RPC_V83
// Only direct v81 regression tests have no budget. Exclude such synthetic
// calls from the new counters and reject a span containing any of them.
void rpc_record81(unsigned ret,unsigned done,uint32_t next)
{
    rpc_record83(ret,done,next,~0u);
}
__attribute__((noinline,section("rpc_exit_probe")))
void rpc_record83(unsigned ret,unsigned done,uint32_t next,unsigned left)
#else
void rpc_record81(unsigned ret,unsigned done,uint32_t next)
#endif
{
    unsigned kind=ret&1024 ? EXIT_SHORT81 : ret&256 ? EXIT_BUDGET81 : ret&512 ? EXIT_COLD81 :
                  (ret&192)==192 ? EXIT_HANDOFF81 : ret&16384 ? EXIT_STORE81 :
                  ret&2048 ? EXIT_LOAD81 : ret&4096 ? EXIT_SWI81 : ret&8192 ? EXIT_RESTORE81 :
                  ret&128 ? EXIT_GUARD81 : EXIT_LINK81;
    ++rpc_exits81.count[kind];
#ifdef RPC_V83
    rpc_budget_count83(&rpc_exits81.budget,kind,ret&63,left);
#ifdef RPC_V86
    if (kind==EXIT_BUDGET81 && !left) ++rpc_exits81.exact86;
    if (kind==EXIT_SHORT81 && left<=200) {
        unsigned n=ret&63;
        rpc_exits81.cuts5to7+=n>=5 && n<=7;
        rpc_exits81.cuts9to11+=n>=9 && n<=11;
    }
#endif
#endif
#ifdef RPC_V82
    // Only completed copies carry the short marker. A branch or fault
    // inside one is an ordinary link/guard and cannot inflate the count.
    if (kind==EXIT_SHORT81) {
        unsigned n=ret&63;
        rpc_exits81.short_words+=n;
        if (n>=12) {
            if (n<16) ++rpc_exits81.cuts12;
            else ++rpc_exits81.cuts16;
            rpc_exits81.extended+=n;
        }
    }
#endif
    rpc_exits81.tiny+=done<=4;
    rpc_exits81.empty+=!done;
    // Pseudorandom thinning avoids phase lock with short loops. Cancel
    // different keys on collision; survivors are lower bounds, never a
    // sum of different PCs. Independent tables allow overlapping scopes.
    unsigned x=rpc_rng81;
    x^=x<<13; x^=x>>17; x^=x<<5;
    rpc_rng81=x;
    if (x&127) return;
    for (unsigned bits=rpc_exitmask81;bits;bits&=bits-1) {
        struct rpc_span81 *s=&rpc_spans81[__builtin_ctz(bits)];
        struct rpc_slot81 *v=&s->slot[((next>>2)*2654435761u)>>23];
        ++s->samples;
#ifdef RPC_V83
        // A collision decrements the original vote but contributes no
        // details for the incumbent. Reset only on a fresh assignment.
        if (!v->n || v->pc==next)
            rpc_hot_count83(&rpc_hot83[s-rpc_spans81][v-s->slot],!v->n,
                            kind,ret&63,left);
#endif
#ifdef RPC_V82
        // Track the majority candidate among planned handoffs alone.
        // Unlike the all-reasons table this is a single cancellation
        // counter. Report the surviving minimum, not a frequency estimate.
        if (kind==EXIT_HANDOFF81) {
            ++s->planned_samples;
            if (!s->planned.n) s->planned.pc=next;
            if (s->planned.pc==next) ++s->planned.n;
            else --s->planned.n;
        }
#endif
        if (!v->n) v->pc=next;
        if (next==v->pc) ++v->n;
        else --v->n;
    }
}
static void rpc_open81(unsigned i)
{
    struct rpc_span81 *s=&rpc_spans81[i];
    memset(s,0,sizeof *s);
    s->base=rpc_exits81;
#ifdef RPC_V84
#ifdef RPC_V85
#ifdef RPC_V86
    s->sample86=rpc_batch.sample86;
    s->first86=rpc_batch.first86;
    s->compact86=rpc_batch.compact86;
    s->extra86=rpc_batch.extra86;
#endif
    s->carry85=rpc_batch.carry85;
    s->flags85=rpc_batch.flags85;
    s->reuse85=rpc_batch.reuse85;
    s->avoid85=rpc_batch.avoid85;
    s->pool85=rpc_batch.pool85;
    s->rebuilt85=rpc_batch.rebuilt85;
    s->probes85=rpc_batch.probes85;
    s->hits85=rpc_batch.hits85;
    s->exact85=rpc_batch.exact85;
#endif
    s->calls84=rpc_batch.call84;
    s->joins84=rpc_batch.join84;
    s->flags84=rpc_batch.flags84;
    s->tail84=rpc_batch.tail84;
#endif
#ifdef RPC_V83
    s->vector83=rpc_batch.vector83;
    s->resume83=rpc_batch.resume83;
    s->status83=rpc_batch.status83;
#endif
    s->bad_length=rpc_bad_length81;
    s->wide=rpc_wide81;
    s->indexed=rpc_indexed81;
    s->kept=rpc_batch.watch_kept;
    s->busy=rpc_batch.watch_busy;
    s->revoked=rpc_batch.unwatch;
    memcpy(s->returns,rpc_return81,sizeof s->returns);
    if (rpc_profile80) rpc_exitmask81|=1u<<i;
}
static void rpc_close81(unsigned i,unsigned valid)
{
    struct rpc_span81 *s=&rpc_spans81[i];
    const char *name=i==0 ? "desktop" : i==1 ? "scene" : "stream";
#ifdef RPC_V84
#ifdef RPC_V85
    printf("Cache85 scope=%s valid=%u set_skip=%u page_skip=%u recycled=%u rebuilt=%u\n",
           name,!!valid,rpc_batch.reuse85-s->reuse85,rpc_batch.avoid85-s->avoid85,
           rpc_batch.pool85-s->pool85,rpc_batch.rebuilt85-s->rebuilt85);
    printf("Carry85 scope=%s valid=%u paths=%u flags=%u\n",name,!!valid,
           rpc_batch.carry85-s->carry85,rpc_batch.flags85-s->flags85);
#ifdef RPC_V86
    printf("Length86 scope=%s valid=%u compact=%u extra=%u cuts5to7=%llu cuts9to11=%llu\n",
           name,!!valid,rpc_batch.compact86-s->compact86,rpc_batch.extra86-s->extra86,
           rpc_exits81.cuts5to7-s->base.cuts5to7,rpc_exits81.cuts9to11-s->base.cuts9to11);
#endif
#ifdef RPC_DISPATCH86
    printf("Dispatch86 scope=%s valid=%u sampled=%u first_way=%u exact=%llu\n",
           name,!!valid,rpc_batch.sample86-s->sample86,rpc_batch.first86-s->first86,
           rpc_exits81.exact86-s->base.exact86);
#elif defined(RPC_DISPATCH85)
    printf("Dispatch85 scope=%s valid=%u probes=%u hits=%u exact=%u\n",name,!!valid,
           rpc_batch.probes85-s->probes85,rpc_batch.hits85-s->hits85,
           rpc_batch.exact85-s->exact85);
#endif
#endif
    printf("Carry84 scope=%s valid=%u calls=%u joins=%u flags=%u\n",
           name,!!valid,rpc_batch.call84-s->calls84,rpc_batch.join84-s->joins84,
           rpc_batch.flags84-s->flags84);
#endif
    unsigned invalid=rpc_bad_length81-s->bad_length;
    unsigned unwatched=rpc_trace80.untrusted-rpc_mark80[i].untrusted-invalid;
#ifdef RPC_V83
    printf("Bridge83 scope=%s valid=%u vector=%u resume=%u status=%u\n",name,!!valid,
           rpc_batch.vector83-s->vector83,rpc_batch.resume83-s->resume83,
           rpc_batch.status83-s->status83);
#endif
#ifdef RPC_V82
#define WATCH_DELTA82(field) (rpc_trace80.field##82-rpc_mark80[i].field##82)
    printf("Watch82 scope=%s valid=%u observed=%u tried=%u armed=%u remap=%u rejected=%u spent=%u\n",
           name,!!valid,WATCH_DELTA82(observed),WATCH_DELTA82(tried),WATCH_DELTA82(armed),
           WATCH_DELTA82(remap),WATCH_DELTA82(rejected),WATCH_DELTA82(spent));
#undef WATCH_DELTA82
#ifdef RPC_V83
#define WATCH_DELTA83(field) (rpc_trace80.field##83-rpc_mark80[i].field##83)
    printf("Watch83 scope=%s valid=%u vram=%u armed=%u writes=%u detached=%u stale=%u blocked=%u missing=%u moved=%u\n",
           name,!!valid,WATCH_DELTA83(vram),WATCH_DELTA83(armed),WATCH_DELTA83(writes),
           WATCH_DELTA83(detached),WATCH_DELTA83(stale),WATCH_DELTA83(blocked),
           WATCH_DELTA83(missing),WATCH_DELTA83(moved));
#undef WATCH_DELTA83
#endif
#endif
    printf("JIT81 scope=%s valid=%u wide_builds=%u indexed_builds=%u kept=%u busy=%u revoked=%u bad_length=%u unwatched=%u\n",
           name,!!valid,rpc_wide81-s->wide,rpc_indexed81-s->indexed,
           rpc_batch.watch_kept-s->kept,rpc_batch.watch_busy-s->busy,rpc_batch.unwatch-s->revoked,invalid,unwatched);
    unsigned r[6];
    for (unsigned k=0;k<6;k++) r[k]=rpc_return81[k]-s->returns[k];
    printf("Return81 scope=%s valid=%u bl=%u returns=%u matched=%u probes=%u key_hits=%u seeded=%u\n",
           name,!!valid,r[0],r[1],r[2],r[3],r[4],r[5]);
    if (rpc_profile79) {
        const struct rpc_count79 a=rpc_counts79,b=rpc_span79[i].mark;
        unsigned long long visits=a.entries-b.entries, fall=a.fall-b.fall;
        unsigned long long edge=a.boundary-b.boundary, indexed=a.indexed_laps-b.indexed_laps;
        unsigned ok=fall<=visits && edge<=visits-fall && indexed<=a.laps-b.laps;
        printf("Region81 scope=%s valid=%u indexed_laps=%llu boundary=%llu budget=%llu\n",
               name,!!valid && ok,indexed,edge,ok ? visits-fall-edge : 0ULL);
    }
    if (!(rpc_exitmask81&(1u<<i))) return;
    rpc_exitmask81&=~(1u<<i);
#ifdef RPC_V84
    // Each eligible exit comes from the same probe as Budget83.short4plus.
    // fit = validated chains attempted, continued excludes entry guards.
    unsigned long long eligible=rpc_exits81.budget.tail[3]-s->base.budget.tail[3];
    unsigned fit=rpc_batch.tail84.fit-s->tail84.fit;
    unsigned ran=rpc_batch.tail84.continued-s->tail84.continued;
    unsigned words=rpc_batch.tail84.words-s->tail84.words;
    printf("Tail84 scope=%s valid=%u eligible=%llu fit=%u continued=%u words=%u\n",
           name,!!valid && fit<=eligible && ran<=fit && ran<=words &&
           rpc_exits81.budget.missing==s->base.budget.missing,eligible,fit,ran,words);
#endif
#ifdef RPC_V82
    printf("Short82 scope=%s valid=%u words=%llu cuts12=%llu cuts16=%llu extended_words=%llu "
           "planned_samples=%u planned_pc=%08x planned_min_hits=%u\n",
           name,!!valid,rpc_exits81.short_words-s->base.short_words,
           rpc_exits81.cuts12-s->base.cuts12,rpc_exits81.cuts16-s->base.cuts16,
           rpc_exits81.extended-s->base.extended,s->planned_samples,
           s->planned.n ? s->planned.pc : 0,s->planned.n);
#endif
    struct rpc_slot81 best={0};
    unsigned winner=0;
    for (unsigned k=1;k<512;k++) if (s->slot[k].n>s->slot[winner].n) winner=k;
    if (s->slot[winner].n) best=s->slot[winner];
#ifdef RPC_V83
    rpc_budget_print83(name,valid,&rpc_exits81.budget,&s->base.budget,
                       best.pc,best.n ? &rpc_hot83[i][winner] : NULL);
#endif
    unsigned long long total=0,d[EXIT_REASONS81];
    for (unsigned k=0;k<EXIT_REASONS81;k++) total+=d[k]=rpc_exits81.count[k]-s->base.count[k];
    printf("Exit81 scope=%s valid=%u chains=%llu short=%llu budget=%llu cold=%llu planned=%llu "
           "store=%llu load=%llu swi=%llu restore=%llu guard=%llu link=%llu le4=%llu empty=%llu "
           "samples=%u next_pc=%08x min_hits=%u\n",name,!!valid,total,
           d[EXIT_SHORT81],d[EXIT_BUDGET81],d[EXIT_COLD81],d[EXIT_HANDOFF81],d[EXIT_STORE81],d[EXIT_LOAD81],
           d[EXIT_SWI81],d[EXIT_RESTORE81],d[EXIT_GUARD81],d[EXIT_LINK81],
           rpc_exits81.tiny-s->base.tiny,rpc_exits81.empty-s->base.empty,s->samples,best.pc,best.n);
}
