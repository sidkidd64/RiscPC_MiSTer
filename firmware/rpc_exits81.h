// SPDX-License-Identifier: GPL-2.0-only
// One native chain returning to C is one event, even if a direct handler
// resumes immediately. Training votes, linked hops and interpreter entries
// have different denominators. No fetch, MMU lookup or code pointer here.
enum rpc_reason81 { EXIT_SHORT81, EXIT_BUDGET81, EXIT_COLD81, EXIT_HANDOFF81, EXIT_STORE81, EXIT_LOAD81,
                    EXIT_SWI81, EXIT_RESTORE81, EXIT_GUARD81, EXIT_LINK81, EXIT_REASONS81 };
static struct rpc_totals81 {
    unsigned long long count[EXIT_REASONS81], tiny, empty;
} rpc_exits81;
static struct rpc_span81 {
    struct rpc_totals81 base;
    unsigned wide,indexed,kept,busy,revoked,returns[6],samples,bad_length;
    struct rpc_slot81 { uint32_t pc; unsigned n; } slot[512];
} rpc_spans81[3];
unsigned rpc_exitmask81;
static unsigned rpc_rng81=0x143d529bu;
void rpc_record81(unsigned ret,unsigned done,uint32_t next)
{
    unsigned kind=ret&1024 ? EXIT_SHORT81 : ret&256 ? EXIT_BUDGET81 : ret&512 ? EXIT_COLD81 :
                  (ret&192)==192 ? EXIT_HANDOFF81 : ret&16384 ? EXIT_STORE81 :
                  ret&2048 ? EXIT_LOAD81 : ret&4096 ? EXIT_SWI81 : ret&8192 ? EXIT_RESTORE81 :
                  ret&128 ? EXIT_GUARD81 : EXIT_LINK81;
    ++rpc_exits81.count[kind];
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
    unsigned invalid=rpc_bad_length81-s->bad_length;
    unsigned unwatched=rpc_trace80.untrusted-rpc_mark80[i].untrusted-invalid;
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
    struct rpc_slot81 best={0};
    for (unsigned k=0;k<512;k++) if (s->slot[k].n>best.n) best=s->slot[k];
    unsigned long long total=0,d[EXIT_REASONS81];
    for (unsigned k=0;k<EXIT_REASONS81;k++) total+=d[k]=rpc_exits81.count[k]-s->base.count[k];
    printf("Exit81 scope=%s valid=%u chains=%llu short=%llu budget=%llu cold=%llu planned=%llu "
           "store=%llu load=%llu swi=%llu restore=%llu guard=%llu link=%llu le4=%llu empty=%llu "
           "samples=%u next_pc=%08x min_hits=%u\n",name,!!valid,total,
           d[EXIT_SHORT81],d[EXIT_BUDGET81],d[EXIT_COLD81],d[EXIT_HANDOFF81],d[EXIT_STORE81],d[EXIT_LOAD81],
           d[EXIT_SWI81],d[EXIT_RESTORE81],d[EXIT_GUARD81],d[EXIT_LINK81],
           rpc_exits81.tiny-s->base.tiny,rpc_exits81.empty-s->base.empty,s->samples,best.pc,best.n);
}
