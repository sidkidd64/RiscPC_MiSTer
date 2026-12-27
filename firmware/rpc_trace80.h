// SPDX-License-Identifier: GPL-2.0-only
// The recorder runs in its own copy of the linker. The normal inner
// chain has no probes. A 200-instruction slice can attempt at most
// 200 links. Only the successful prefix reported in r11 is examined.
struct j_edge80 {
    uint32_t r15;
    struct j_block *source;
    uint32_t state, result;
};
_Static_assert(sizeof(struct j_edge80)==16,"A32 recording stride");
static struct j_edge80 j_edges80[200];
#if defined(RPC_V81) && !defined(RPC_NO_RAS81)
#include "rpc_return81.h"
#endif
struct j_vote80 {
    uint32_t key, site, target, opcode;
    unsigned votes, ready;
};
static struct j_vote80 j_votes80[J_SLOTS];
static uint16_t j_queue80[32];
static unsigned j_wait80,j_countdown80=53,j_seed80=0x5eed1234;

#if defined(RPC_V82) && !defined(RPC_NO_REARM82)
// A stream often populates writable code/data pages once, then enters
// their blocks only via native links. Those hits never reach j_valid's
// ordinary C retry. Charge one vote per *different* sampled slice and
// one attempt per slot until the next complete translation reset.
// No per-edge work in the normal A32 linker. A slot collision or a
// wrapped timestamp can only change when we check, never what we trust.
enum { J_REARM82=4 };
static struct j_heat82 {
    uint16_t last;
    uint8_t votes;
} j_retry82[J_SLOTS];

static void j_sample82(unsigned slot,unsigned *candidate)
{
    ++rpc_trace80.observed82;
    struct j_heat82 *h=j_retry82+slot;
    if (h->votes==J_REARM82) { ++rpc_trace80.spent82; return; }
    // completed is a multiple of 200 outside the interpreter's counters.
    uint16_t slice=(uint16_t)(rpc_batch.completed>>3);
    if (h->votes && h->last==slice) return;
    h->last=slice;
    if (h->votes<J_REARM82-1) { ++h->votes; return; }
    if (*candidate==J_SLOTS) {
        *candidate=slot;
        h->votes=J_REARM82;
    }
}

// At most one scan of both write banks per sampled chain. Do this after
// learning so no event can retroactively qualify for trace training.
// Nothing here walks a guest page table or accesses a device.
static void j_rearm82(unsigned slot)
{
    struct j_block *b=j_cache+slot;
    uint32_t pc=b->key&~3u;
    struct rpc_watch *w=j_watch+slot;
    const struct mapping *m=rpc_entry(pc,0);
    ++rpc_trace80.tried82;
#ifdef RPC_V83
    int video83=m->tag==rpc_tag(pc) && rpc_video_backing83(m->base);
    rpc_trace80.vram83+=video83;
#endif
    if (b->trusted || (b->other&J_TRACE) || !b->count || b->count>J_MAX ||
        w->prev || w->trusted!=&b->trusted || !w->revoked) {
#ifdef RPC_V83
        ++rpc_trace80.detached83;
#endif
        ++rpc_trace80.rejected82;
        return;
    }
    if (m->tag!=rpc_tag(pc) || m->base!=w->revoked) {
#ifdef RPC_V83
        if (m->tag!=rpc_tag(pc)) ++rpc_trace80.missing83;
        else ++rpc_trace80.moved83;
#endif
        ++rpc_trace80.remap82;
        return;
    }
    // Compare the entire linear body, even if a shorter prefix ran.
    // rpc_watch_code refuses page tables and revokes direct write grants
    // (including aliases and secondary ways) before publishing trust.
    int ok;
#ifdef RPC_WATCH83
    if (video83) {
        ok=rpc_arm_video83(w,&b->trusted,m->base,j_snapshot[slot],pc,b->count);
        rpc_trace80.armed83+=ok;
    } else
#endif
    ok=rpc_rearm_snapshot(w,&b->trusted,m->base,j_snapshot[slot],
                          (pc>>2)&255,b->count,1);
    if (ok) ++rpc_trace80.armed82;
    else {
#ifdef RPC_V83
        if (rpc_rearm_snapshot(w,&b->trusted,m->base,j_snapshot[slot],
                               (pc>>2)&255,b->count,0)) ++rpc_trace80.blocked83;
        else ++rpc_trace80.stale83;
#endif
        ++rpc_trace80.rejected82;
    }
}
#endif

static void j_clear80(void)
{
    memset(j_votes80,0,sizeof j_votes80);
#if defined(RPC_V82) && !defined(RPC_NO_REARM82)
    memset(j_retry82,0,sizeof j_retry82);
#endif
    j_wait80=0;
    j_countdown80=53;
}

// No link is executing when this runs. Unpublish an entire old body,
// including short forms, before re-entering the regular W^X compiler.
// A replaced, revoked or remapped block can at worst lose a prediction.
static __attribute__((noinline,cold)) void j_refresh80(void)
{
    while (j_wait80) {
        unsigned slot=j_queue80[--j_wait80];
        struct j_block *b=j_cache+slot;
        const struct j_vote80 *v=j_votes80+slot;
        if (!v->ready || b->key!=v->key || !b->count || !b->trusted) continue;
        rpc_unlink(j_watch+slot);
        b->count=0;
        b->trusted=NULL;
        b->other=1; // clear the trace bit and compile on the next visit
        ++rpc_trace80.rebuild;
    }
    // Vary the gap to avoid locking to a short repeating guest period.
    j_seed80=j_seed80*1664525u+1013904223u;
    j_countdown80=128+(j_seed80>>25);
}

static __attribute__((noinline)) void j_learn80(unsigned hops,uint32_t mask)
{
    ++rpc_trace80.samples;
    rpc_trace80.edges+=hops;
#if defined(RPC_V82) && !defined(RPC_NO_REARM82)
    unsigned candidate=J_SLOTS;
#endif
#if defined(RPC_V81) && !defined(RPC_NO_RAS81)
    struct j_ras81 ras={.depth=0};
#endif
    for (unsigned i=0;i<hops;++i) {
#if defined(RPC_V81) && !defined(RPC_NO_RAS81)
        j_return81(&ras,i,hops,mask);
#endif
        const struct j_edge80 *ev=j_edges80+i;
        struct j_block *b=ev->source;
        unsigned n=ev->result+256, slot=b-j_cache;
#ifdef RPC_CACHE85
        if (n && n<=b->count) j_sample85(slot);
#endif
        if (!n || n>b->count || !b->trusted) {
#ifdef RPC_V81
            rpc_bad_length81+=!n || n>b->count;
#endif
#if defined(RPC_V82) && !defined(RPC_NO_REARM82)
            if (rpc_stream_active && n && n<=b->count && !(b->other&J_TRACE))
                j_sample82(slot,&candidate);
#endif
            ++rpc_trace80.untrusted;
            continue;
        }
        uint32_t start=b->key&~3u, dest=(ev->r15-8)&mask;
        if ((dest^start)>=1024) { ++rpc_trace80.cross; continue; }
        if (n>=J_MAX) { ++rpc_trace80.full; continue; }
        uint32_t site=b->other&J_TRACE ? j_snapshot[slot][n-1] : start+4*(n-1);
        if (site==dest || (dest&1023)>=1016 || (site&1023)>=1016) continue;
        // A trusted grant here is either immutable ROM or a watched
        // physical code page. No guest fetch, fault or MMIO for training.
        uint32_t op=b->trusted[(site>>2)&255];
        unsigned cond=op>>28, kind=(op>>25)&7;
        unsigned branch=kind==5 && cond<14 && !(op&(1u<<24)) &&
                        site+8+((int32_t)(op<<8)>>6)==dest && dest!=start;
        unsigned move=(op&0xfffffff0)==0xe1a0f000 && (op&15)!=15;
        unsigned load=cond==14 && (op&(1u<<20)) && !(op&(1u<<22)) &&
                  (((kind==2 || kind==3) && ((op>>12)&15)==15) ||
                   (kind==4 && (op&0x8000)));
        if (!branch && !move && !load) continue;
        ++rpc_trace80.candidates;
        struct j_vote80 *v=j_votes80+slot;
        if (v->key==b->key && v->ready) continue;
        if (v->key!=b->key || v->site!=site || v->target!=dest || v->opcode!=op) {
            if (v->key==b->key && v->votes) { --v->votes; continue; }
            *v=(struct j_vote80){b->key,site,dest,op,1,0};
            continue;
        }
        // Do not turn a single cold jump into a permanent trace.
        if (++v->votes>=8 && j_wait80<32) {
            v->ready=1;
            j_queue80[j_wait80++]=slot;
        }
    }
#if defined(RPC_V82) && !defined(RPC_NO_REARM82)
    if (candidate!=J_SLOTS) j_rearm82(candidate);
#endif
}

// Instrument only Profile80. PUSH/POP preserves even a dirty register
// cache. Non-S additions preserve NZCV on both the hot and cold paths.
static void j_hit80(struct j_emit *e,unsigned *counter)
{
    if (!rpc_profile80) return;
    je(e,0xe92d00c0); // PUSH {r6,r7}
    j_li(e,6,(uintptr_t)counter);
    je(e,0xe5967000);
    je(e,0xe2877001);
    je(e,0xe5867000);
    je(e,0xe8bd00c0);
}

// A trained taken Bcc can retain cached values and live flags through
// the edge. The cold fall-through must commit exactly the original
// prefix, including the branch, and leave via the standard link path.
static void j_taken80(struct j_emit *e,uint32_t pc,uint32_t dest,unsigned n,unsigned cc)
{
    if ((dest&1023)<e->pending) j_commit(e,0);
    j_restore(e);
    unsigned skip=e->at;
    je(e,(cc<<28)|0x0a000000);
    unsigned saved[(offsetof(struct j_emit,guards)-offsetof(struct j_emit,forwarded))/sizeof(unsigned)];
    memcpy(saved,(char *)e+offsetof(struct j_emit,forwarded),sizeof saved);
    e->pending+=4;
    j_commit(e,0);
    j_hit80(e,&rpc_trace80.miss);
    j_link_return(e,n+1);
    j_patch(e,skip);
    memcpy((char *)e+offsetof(struct j_emit,forwarded),saved,sizeof saved);
    unsigned d=(dest<pc ? pc-dest : dest-pc)>>2;
    je(e,(dest<pc ? 0xe2444f00:0xe2844f00)|d);
    j_hit80(e,&rpc_trace80.hit);
}

// The load or return has already retired. Validate its *live* complete
// next address before entering any predicted code. Compare the pipeline
// value, ignoring only NZCV/mode as appropriate to the guest width.
static void j_indirect80(struct j_emit *e,uint32_t dest,unsigned n)
{
    j_commit(e,0);
    je(e,0xe0248003);
    je(e,e->psr==4 ? 0xe7f78158 : 0xe1a08128);
    je(e,0xe3580000|(((dest>>2)&255)+2));
    if (rpc_profile80) {
        unsigned matched=e->at;
        je(e,0x0a000000);
        j_hit80(e,&rpc_trace80.miss);
        j_link_return(e,n);
        j_patch(e,matched);
        j_hit80(e,&rpc_trace80.hit);
    } else {
        je(e,0x13e0c000|(255-n));
        je(e,0x112fff1e);
    }
    e->forwarded=e->apsr=0;
}
