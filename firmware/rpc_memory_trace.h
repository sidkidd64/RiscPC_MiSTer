// SPDX-License-Identifier: GPL-2.0-only
// Observe guest requests. Never issue guest SWIs or modify their results.
#include "rpc_rma.h"
#include "rpc_errtext.h"

static unsigned rpc_trace70;
// Observe one known UniBoot AddToRMA request on the isolated 71 profile.
// The X form returns with V set on error. Trace only up to the matching
// caller or the bounded timeout. Do not write to the guest or retry the SWI.
static struct {
    uint32_t resume, mode, table;
    unsigned long long deadline;
    unsigned seen;
} add71;

static __attribute__((noinline)) void rpc_rma_request71(void)
{
    uint32_t next;
    if (add71.seen || rpc_stream_active || last_op!=0xef02002a ||
        current>UINT32_MAX-8 || !inspect(current+4,&next,sizeof next) ||
        next!=0x628f0028) return;
    add71.seen=1;
    add71.resume=current+4;
    add71.mode=arm.mode;
    add71.table=sysreg[2];
    add71.deadline=steps+2000000;
    rpc_batch.trace=1;
    rpc_batch.boundary=0;
    printf("RMA auto requested=135168 pc=%08x steps=%llu\n",current,steps);
}

static void rpc_rma_return71(uint32_t pc,uint32_t op)
{
    if (!add71.resume) return;
    const char *status;
    if (pc==add71.resume && arm.mode==add71.mode && sysreg[2]==add71.table &&
        op==0x628f0028)
        status=arm.reg[ARM_MODE_32(arm.mode) ? 16 : 15]&VFLAG ? "error":"ok";
    else if (steps>=add71.deadline) status="timeout";
    else return;
    add71.resume=0;
    printf("RMA auto result=%s pc=%08x steps=%llu\n",status,pc,steps);
}
static struct {
    unsigned reads, requests, bytes, changes, events, windows, reports, helper;
    unsigned long long due, last_read, claim_at;
    unsigned width, height, bpp;
    struct rpc_rma_info previous;
} trace70;

static __attribute__((noinline)) void rpc_rma_sample(const char *phase, int force)
{
    if (!rpc_trace70 || !wimp_init) return;
    struct rpc_rma_info a;
    int valid=rpc_rma_measure(&a);
    struct rpc_rma_info *p=&trace70.previous;
    if (!force && p->status && !strcmp(p->status,a.status) &&
        p->size==a.size && p->free_bytes==a.free_bytes &&
        p->largest==a.largest && p->holes==a.holes && p->tail==a.tail) return;
    if (trace70.reports>=(force ? 120u : 80u)) return;
    trace70.reports++;
    *p=a;
    printf("RMA sample phase=%s status=%s steps=%llu reads=%llu polls=%u",
           phase,a.status,steps,(unsigned long long)rpc_ide.reads,wimp_poll+wimp_idle);
    if (valid) printf(" size=%u free=%u largest=%u holes=%u tail=%u",
                      a.size,a.free_bytes,a.largest,a.holes,a.tail);
    printf(" claims=%u last_bytes=%u last_at=%llu resize=%u\n",trace70.requests,
           trace70.bytes,trace70.claim_at,trace70.changes);
}

// Rate-limit discretionary probes in guest steps. Keep error and transition
// snapshots independent of the regular samples and out of the graphics loop.
static __attribute__((noinline)) void rpc_memory_event(unsigned number)
{
    if (number==0x6f || number==0x71)
        number=arm.reg[number==0x6f ? 10 : 12]&0xfdffffu;
    if (rpc_errtext_call(number)) {
        if (rpc_errtext_swi(number)) rpc_rma_sample("diagnostic",1);
        return;
    }
    const unsigned r0=arm.reg[0];
    // Our separate test utility supplies the OS_Module 5 read-back in
    // R2/R3 at its next ReadDynamicArea. A hint only, no privileged action.
    if (number==0x5c && r0==1 && arm.reg[4]==0x70000007 &&
        arm.reg[5]<=1 && trace70.helper<8) {
        trace70.helper++;
        printf("RMA utility phase=%s largest=%u free=%u steps=%llu\n",
               arm.reg[5] ? "after":"before",arm.reg[2],arm.reg[3],steps);
        rpc_rma_sample("utility",1);
        return;
    }
    if (number==0x1e && (r0==6 || r0==13)) {
        if (r0==13 && (int32_t)arm.reg[3]<=0) return;
        ++trace70.requests;
        trace70.bytes=arm.reg[3];
        trace70.claim_at=steps;
        if (arm.reg[3]<4096 || rpc_stream_active || !rpc_realtime ||
            trace70.reads>=24 || steps<trace70.last_read+100000) return;
        ++trace70.reads;
        trace70.last_read=steps;
        rpc_rma_sample(r0==6 ? "claim":"extend",0);
        return;
    }
    if (number==0x2a && (r0==1 || r0==4)) {
        if (++trace70.changes<=24)
            printf("RMA resize_request area=%u delta=%d pc=%08x steps=%llu\n",
                   r0,(int32_t)arm.reg[1],current,steps);
    } else if (number!=5 && !(number==0x65 && (r0==0 || r0==3)) &&
               number!=0x400de && number!=0x400df) return;
    if (!rpc_realtime || trace70.events>=48 || steps<trace70.due ||
        rpc_stream_active) return;
    ++trace70.events;
    trace70.due=steps+1000000;
    rpc_rma_sample(number==5 ? "cli" : number==0x65 ? "mode" :
                   number==0x2a ? "resize":"wimp",0);
}

// Direct guest requests only. X bit already removed by rpc_swi_observe.
// Never inspect arguments, music bytes, notes, or guest string pointers.
// Nothing here reports whether a guest module accepted a request.
struct rpc_sound_calls {
    unsigned enabled, midi, tx, cd_play, linear, volume, voices;
};
static struct rpc_sound_calls rpc_sound_calls;

static inline void rpc_sound_swi(unsigned n)
{
    if (n-0x404c0u<0x40) { // Acorn MIDI SWI chunk
        ++rpc_sound_calls.midi;
        if (n-0x404c9u<=0x15) ++rpc_sound_calls.tx;
    } else if (n==0x4124b || n==0x4124c) ++rpc_sound_calls.cd_play;
    else if (n==0x40145) ++rpc_sound_calls.linear;
    else if (n==0x40180) ++rpc_sound_calls.volume;
    else if (n==0x40186 || n==0x40189) ++rpc_sound_calls.voices;
}

static inline void rpc_memory_swi(unsigned number)
{
    if (rpc_sound_calls.enabled && rpc_realtime && wimp_init &&
        __builtin_expect(number-0x40140u <= 0x4124cu-0x40140u,0))
        rpc_sound_swi(number);
    if (!rpc_trace70) return;
    if (number==0x2a && arm.reg[0]==1 && arm.reg[1]==135168)
        rpc_rma_request71();
    if (wimp_init &&
        (rpc_errtext_call(number) || number==0x1e || number==5 || number==0x2a ||
         number==0x65 || number==0x6f || number==0x71 || number==0x5c ||
         number==0x400de || number==0x400df))
        rpc_memory_event(number);
}

static void rpc_memory_interval(unsigned w, unsigned h, unsigned depth)
{
    if (!rpc_trace70 || !rpc_realtime || !wimp_init) return;
    if (w!=trace70.width || h!=trace70.height || depth!=trace70.bpp) {
        trace70.width=w; trace70.height=h; trace70.bpp=depth;
        if (trace70.windows<12) {
            ++trace70.windows;
            printf("RMA screen width=%u height=%u bpp=%u steps=%llu\n",w,h,depth,steps);
            rpc_rma_sample("screen",1);
        }
    } else if (!rpc_stream_active && trace70.reports<80) rpc_rma_sample("live",0);
}
