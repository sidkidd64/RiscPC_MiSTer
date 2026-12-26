// SPDX-License-Identifier: GPL-2.0-only
// Second pass for closed A32 regions. Its input is the first compiler's
// accepted path, never a new guest address. The same key, grant, code
// watch or whole linear snapshot is checked by j_chain on every entry.
// Partial forms are still produced by the first compiler.
#ifndef RPC_CHAIN77
extern uint32_t rpc_loops78, rpc_loads78, rpc_branches78;

// Keep the first pass register map alive across a straight local B,
// or emit a private exit for a conditional return / distant Bcc. Never
// let an incoming branch, a PSR return or a page wrap see a lazy PC.
static unsigned j_branch78(struct j_emit *e,uint32_t op,unsigned n,uint32_t pc)
{
    unsigned cc=op>>28, branch=(op&0x0f000000)==0x0a000000;
    unsigned ret=(op&0x0ffffff0)==0x01a0f000 && (op&15)!=15;
    if ((!branch && !ret) || cc==15 || !rpc_edges77()) return 0;
    uint32_t target=pc+8+((int32_t)(op<<8)>>6);
    if (cc==14) {
        if (!branch || (target^pc)>=1024 || (target&1023)<e->pending ||
            (target&1023)>=1016) return 0;
        for (unsigned i=0;i<n;++i) if (e->path[i]==target) return 0;
        // Move the uncommitted PC by exactly the same displacement.
        // Leave the pending increment and all condition codes intact.
        unsigned d=(target<pc ? pc-target:target-pc)>>2;
        je(e,(target<pc ? 0xe2444f00 : 0xe2844f00)|d);
        return 1;
    }
    if (branch && (n>=12 || target==e->path[0] || n+2+(op&0xffffff)<J_MAX)) return 0;
    j_restore(e);
    unsigned skip=e->at;
    je(e,((cc^1)<<28)|0x0a000000);
    // Only the taken path pays for the stores. j_commit and a plain
    // AL branch modify only this prefix of the emitter (and e->at).
    unsigned saved[(offsetof(struct j_emit,guards)-offsetof(struct j_emit,forwarded))/sizeof(unsigned)];
    memcpy(saved,(char *)e+offsetof(struct j_emit,forwarded),sizeof saved);
    j_commit(e,ret);
    if (ret) {
        if (e->forwarded!=(op&15)+1) j_load(e,8,op&15);
        j_pc(e,1);
    } else {
        j_one(e,(op&0x0fffffff)|0xe0000000,n,pc,0);
    }
    j_link_return(e,n+1);
    j_patch(e,skip);
    memcpy((char *)e+offsetof(struct j_emit,forwarded),saved,sizeof saved);
    e->pending+=4;
    return 2;
}

#ifndef RPC_BASE78
#include "rpc_path79.h"
#endif
struct j_plan78 {
#ifndef RPC_BASE78
    unsigned calls, link, products;
#endif
    unsigned used, written, live, flags, needs_nzcv, force, alu;
    unsigned src[16], reg[16], words[J_MAX], check_at[2], checks;
    unsigned read, read_index, end_cc, fall;
    unsigned stride; // positive natural-size writeback, or 0 for an invariant read
};

static inline void j_use78(struct j_plan78 *p,unsigned guest)
{
    p->used|=1u<<guest;
    if (!(p->written&(1u<<guest))) p->live|=1u<<guest;
}

// Decode only ordinary data processing, AL register returns with an
// invariant source, direct branches and at most one guarded word/byte
// read. No stores, CP15, PSR writes, bank switches or opaque callbacks.
// Reject special encodings even if the first pass happened to accept them.
static int j_plan_region78(struct j_plan78 *p,const struct j_emit *e,
                           const uint32_t *base,unsigned n)
{
    unsigned pc=e->path[0];
#ifndef RPC_BASE78
    unsigned until=0, inverse=0;
#endif
    for (unsigned g=0;g<16;++g) p->src[g]=g;
    for (unsigned i=0;i<n;++i) {
        uint32_t here=e->path[i], next=i+1<n ? e->path[i+1] : pc;
        unsigned offset=(here>>2)&255;
        if ((pc^here)>=1024 || offset>=254) return 0;
        uint32_t op=p->words[i]=base[offset];
#ifndef RPC_BASE78
        if (i<until) op=p->words[i]=(op&0x0fffffff)|inverse;
#endif
        unsigned cond=op>>28, kind=(op>>25)&7, rn=(op>>16)&15;
        unsigned rd=(op>>12)&15, rm=op&15, s=(op>>20)&1;
        if (cond==15) return 0;
        if ((op&0x0f000000u)==0x0a000000u) {
            uint32_t target=here+8+((int32_t)(op<<8)>>6);
#ifndef RPC_BASE78
            if (e->folds79&(1u<<i)) {
                until=i+2+(op&0xffffff);
                if (until>=n || e->path[until]!=target || next!=here+4) return 0;
                inverse=(cond^1)<<28;
                if (!p->force) p->needs_nzcv=1;
                continue;
            }
#endif
            if (next!=target || (cond!=14 && i+1!=n)) return 0;
            if (i+1==n) {
                p->end_cc=cond;
                if (cond!=14) {
                    if (!p->force) p->needs_nzcv=1;
                    p->fall=(here+4)-pc;
                }
            }
            continue;
        }
        if ((op&0xfffffff0)==0xe1a0f000 && rm!=15) {
            // Trace through AL register copies too. An invariant source
            // must still match at runtime, even for an immutable ROM.
            unsigned from=p->src[rm];
#ifndef RPC_BASE78
            if (from==16) {
                if (p->link!=next) return 0;
                if (i+1==n) p->end_cc=14;
                continue;
            }
#endif
            if (from==15 || p->checks==2 ||
                (i+1==n && (arm.reg[from]&arm.r15_mask)!=pc)) return 0;
            p->check_at[p->checks++]=(from<<8)|((next>>2)&255);
            if (i+1==n) p->end_cc=14;
            continue;
        }
#ifndef RPC_BASE78
        // At most one local call. Keep its LR value distinct from every
        // entry register so a copied return cannot authorise another call.
        if ((op>>24)==0xeb) {
            if (p->calls || i+1==n || next!=here+8+((int32_t)(op<<8)>>6)) return 0;
            ++p->calls;
            p->link=here+4;
            p->src[14]=16;
            p->used|=1u<<14;
            p->written|=1u<<14;
            if (e->psr==4 && !p->force) p->needs_nzcv=1;
            continue;
        }
#endif
        if (i+1==n || next!=here+4 || rd==15 || rn==15) return 0;
        unsigned read=(op&0xff300000)==0xe5100000; // AL LDR[B] Rd,[Rn,+/-imm12]
#if defined(RPC_V81) && !defined(RPC_NO_INDEX81)
        // AL LDR Rd,[Rn],#4 or AL LDRB Rd,[Rn],#1 only. A single
        // unit stride lets the back edge detect a new permission
        // quarter by testing the low ten bits of the updated Rn.
        // Keep its writeback out of p->written until we have ruled
        // out all other writes to Rn, even inside a predicated join.
        unsigned post=op&0xfff00fff;
        if (post==0xe4900004 || post==0xe4d00001) {
            if (rd==rn) return 0;
            read=1;
            p->stride=op&4095;
            j_use78(p,rn);
            p->src[rn]=15;
        }
#endif
        if (read) {
            if (p->read || (p->written&(1u<<rn))) return 0;
            p->read=op;
            p->read_index=i;
            p->used|=1u<<rd;
            p->written|=1u<<rd;
            p->src[rd]=15;
            continue;
        }
#ifndef RPC_BASE78
        if (!kind && (op&0x90)==0x90 && j_multiply(op)) {
            unsigned wide=(op>>23)&1, acc=(op>>21)&1, pred=cond!=14;
            j_use78(p,rm);
            j_use78(p,(op>>8)&15);
            if (pred || (wide && acc)) j_use78(p,rn);
            if (acc || (wide && pred)) j_use78(p,rd);
            unsigned dest=(1u<<rn)|(wide ? 1u<<rd : 0);
            p->used|=dest;
            p->written|=dest;
            p->src[rn]=15;
            if (wide) p->src[rd]=15;
            if (!p->force && (pred || s)) p->needs_nzcv=1;
            p->flags|=s;
            ++p->products;
            ++p->alu;
            continue;
        }
        if (!kind && rm==15) {
            if (op&16) return 0;
            if (e->psr==4 && !p->force) p->needs_nzcv=1;
        }
#else
        if (!kind && rm==15) return 0;
#endif
        if (kind>1 || (!kind && (op&0x90)==0x90)) return 0;
        unsigned fn=(op>>21)&15, unary=fn==13 || fn==15, test=fn>=8 && fn<=11;
        if ((test && (!s || rd)) || (unary && rn)) return 0;
        if (!unary) j_use78(p,rn);
        if (!kind && rm!=15) {
            j_use78(p,rm);
            if (op&16) {
                unsigned rs=(op>>8)&15;
                if (rs==15) return 0;
                j_use78(p,rs);
            }
        }
        // Only an unconditional ADD/SUB/RSB/CMP/CMN with no carry
        // input kills the incoming NZCV. Logical S preserves at least V.
        unsigned fresh=(fn==2 || fn==3 || fn==4 || fn==10 || fn==11);
        unsigned rrx=!kind && (op&0xff0)==0x60;
        if (!p->force && (cond!=14 || rrx || (fn>=5 && fn<=7) || (s && !fresh)))
            p->needs_nzcv=1;
        if (s && fresh && cond==14 && !rrx) p->force=1;
        p->flags|=s;
        if (!test) {
            if (cond!=14) j_use78(p,rd);
            p->used|=1u<<rd;
            p->written|=1u<<rd;
            p->src[rd]=(op&0xffff0ff0)==0xe1a00000 ? p->src[rm] : 15;
        }
        ++p->alu;
    }
    // Prove there are no other writes to the load base, then test
    // entry predictions against *all* writes, including writeback.
    if (p->read && (p->written&(1u<<((p->read>>16)&15)))) return 0;
#if defined(RPC_V81) && !defined(RPC_NO_INDEX81)
    if (p->stride) p->written|=1u<<((p->read>>16)&15);
#endif
    for (unsigned i=0;i<p->checks;++i)
        if (p->written&(1u<<(p->check_at[i]>>8))) return 0;
    // r9 can hold one checked live data pointer. r10 or r12 holds
    // the remaining budget. r4 and r5 are always guest PC and PSR.
    static const unsigned host[]={6,7,8,1,2,3,9};
    unsigned k=0;
    for (unsigned g=0;g<15;++g) if (p->used&(1u<<g)) {
        if (k>=7-!!p->read) return 0;
        p->reg[g]=host[k++];
    }
    return p->alu!=0;
}

// A read miss or failed target prediction branches to the complete
// first-pass body before changing a single guest register. An unaligned
// word also takes that path, preserving SA-110 rotation. Matching a real
// permission-tagged primary read grant excludes MMIO. No mapping can
// change inside the bounded region. Read the value live on every lap.
static void j_invariant78(struct j_emit *q,uint32_t op)
{
    j_load(q,6,(op>>16)&15);
    unsigned imm=op&4095;
    if (imm) {
        j_li(q,8,imm);
        je(q,(op&(1u<<23)) ? 0xe0866008 : 0xe0466008);
    }
    if (!(op&(1u<<22))) {
        je(q,0xe3160003); // TST r6,#3
        j_guard(q,1,0);
    }
    unsigned start=q->at;
    j_data_index(q,6,9);
    je(q,0xe1c980d0); // LDRD r8,r9,[r9]
    je(q,0xe1a0c006);
    je(q,0xe7c9c013);
    je(q,0xe158000c);
    j_guard(q,1,0);
    for (unsigned i=start;i<q->at;++i) q->check[i>>4]|=1u<<(i&15);
    je(q,0xe7e98056); // UBFX r8,r6,#0,#10
    je(q,0xe0899008); // ADD r9,r9,r8
}

static void j_region78(struct j_emit *e,const uint32_t *base,unsigned n)
{
    if (n<2 || !rpc_edges77()) return;
    uint32_t tail=base[(e->path[n-1]>>2)&255];
    if ((tail&0x0f000000)!=0x0a000000 && (tail&0xfffffff0)!=0xe1a0f000) return;
    struct j_plan78 p={0};
    if (!j_plan_region78(&p,e,base,n)) return;
    struct j_emit q;
    memset(&q,0,offsetof(struct j_emit,code));
    for (unsigned i=0;i<p.checks;++i) {
        j_load(&q,6,p.check_at[i]>>8);
        je(&q,0xe0268003);  // EOR r8,r6,r3
        je(&q,e->psr==4 ? 0xe7f78158 : 0xe1a08128);
        je(&q,0xe3580000|(p.check_at[i]&255));
        j_guard(&q,1,0);
    }
    if (p.read) {
        uint32_t first=p.read;
#if defined(RPC_V81) && !defined(RPC_NO_INDEX81)
        if (p.stride) first&=~4095u; // post-index reads at Rn itself
#endif
        j_invariant78(&q,first);
    }
#ifndef RPC_BASE78
    if (rpc_profile79) je(&q,0xe92d1800); // PUSH {r11,r12} after all guards
#endif
    unsigned save=p.flags || __builtin_popcount(p.used)>3;
    if (save) je(&q,0xe92d040e); // borrow r1-r3 and r10, 16 aligned bytes
    for (unsigned g=0;g<15;++g) if (p.live&(1u<<g)) j_load(&q,p.reg[g],g);
    if (p.needs_nzcv && p.flags) je(&q,0xe1a0c000|e->psr);
    unsigned top=q.at;
#ifndef RPC_BASE78
    // At most 200 laps. The chain uses only the low halfword here.
    if (rpc_profile79) je(&q,0xe28bb801); // ADD r11,r11,#65536
#endif
    if (p.needs_nzcv) je(&q,0xe128f000|(p.flags ? 12:e->psr));
    for (unsigned i=0;i<n;++i) {
        uint32_t op=p.words[i];
#ifndef RPC_BASE78
        if (e->folds79&(1u<<i)) {
            je(&q,(op&0xf0000000)|0x028bb000|((op&0xffffff)+1));
            continue;
        }
        if ((op>>24)==0xeb) {
            j_value79(&q,p.reg[14],(int32_t)(e->path[i]-e->path[0])-4,e->psr==4 && p.flags);
            continue;
        }
        if (!(op&0x0e000000) && (op&0x90)==0x90) {
            unsigned hi=p.reg[(op>>16)&15], lo=(op&0x00a00000) ? p.reg[(op>>12)&15] : 0;
            je(&q,(op&0xf0f00000u)|(hi<<16)|(lo<<12)|(p.reg[(op>>8)&15]<<8)|0x90|p.reg[op&15]);
            continue;
        }
#endif
        if ((op&0x0f000000)==0x0a000000 || (op&0xfffffff0)==0xe1a0f000) continue;
        unsigned rd=p.reg[(op>>12)&15];
        if (p.read && i==p.read_index) {
#if defined(RPC_V81) && !defined(RPC_NO_INDEX81)
            if (p.stride) {
                // Post-index the checked host pointer and independently
                // advance the guest register with full 32-bit wrap.
                unsigned rn=p.reg[(op>>16)&15];
                je(&q,0xe4990000 | (op&0x00400000) | (rd<<12) | p.stride);
                je(&q,0xe2800000 | (rn<<16) | (rn<<12) | p.stride);
                continue;
            }
#endif
            je(&q,0xe5990000 | (op&0x00400000) | (rd<<12));
            continue;
        }
        unsigned fn=(op>>21)&15, rn=p.reg[(op>>16)&15];
        if (fn==13 || fn==15) rn=0;
        if (fn>=8 && fn<=11) rd=0;
        unsigned arg;
        if (op&(1u<<25)) arg=op&4095;
#ifndef RPC_BASE78
        else if ((op&15)==15) {
            j_value79(&q,12,(int32_t)(e->path[i]-e->path[0]),e->psr==4 && p.flags);
            arg=12|(op&0xff0);
        }
#endif
        else {
            arg=p.reg[op&15] | (op&0xff0);
            if (op&16) arg=(arg&255)|(p.reg[(op>>8)&15]<<8);
        }
        je(&q,(op&0xfff00000u)|(rn<<16)|(rd<<12)|arg);
    }
    if (p.flags) je(&q,0xe10fc000); // MRS r12,APSR
    unsigned exit=0;
    if (p.end_cc!=14) {
        unsigned inv=(p.end_cc^1)<<28;
        int32_t d=(int32_t)p.fall;
        unsigned words=(unsigned)(d<0 ? -d:d)>>2;
        if (words>=256) return;
        je(&q,inv|(d<0 ? 0x02444f00 : 0x02844f00)|words);
#ifndef RPC_BASE78
        if (rpc_profile79) je(&q,inv|0x038bb101); // ORRcc r11,r11,#1<<30
#endif
        exit=q.at;
        je(&q,inv|0x0a000000);
    }
    // Debit all but the last lap. The normal link result charges
    // that lap exactly once and publishes the original last guest op.
#if defined(RPC_V81) && !defined(RPC_NO_INDEX81)
    if (p.stride) {
        // The aligned entry and unit stride cannot jump over a 1 KiB
        // boundary. At offset zero MOVS leaves the temporary budget at
        // zero and UXTBNE is skipped. The normal link retires this lap
        // and revalidates the next read, without charging an extra step.
        // Guest flags have already been saved or remain in r4/r5.
        unsigned tmp=p.flags ? 10 : 12;
        unsigned rn=p.reg[(p.read>>16)&15];
        je(&q,0xe1b00b00 | (tmp<<12) | rn); // MOVS tmp,Rn,LSL #22
        if (rpc_profile79) je(&q,0x038bb202); // ORREQ r11,r11,#1<<29
        je(&q,0x16ef007b | (tmp<<12));      // UXTBNE tmp,r11
    } else
#endif
    je(&q,p.flags ? 0xe6efa07b : 0xe6efc07b);
    je(&q,(p.flags ? 0xe35a0000 : 0xe35c0000)|(2*n));
    je(&q,0x224bb000|n);
    je(&q,0x2a000000|((top-q.at-2)&0xffffff));
    if (exit) j_patch(&q,exit);
    if (p.flags) {
        je(&q,0xe7dbc010|e->psr);
        je(&q,0xe1a0000c|(e->psr<<12));
    }
    for (unsigned g=0;g<15;++g) if (p.written&(1u<<g)) j_store(&q,g,p.reg[g]);
    if (save) je(&q,0xe8bd040e);
#ifndef RPC_BASE78
    if (rpc_profile79) j_meter79(&q,n,p.end_cc!=14,p.stride);
#endif
    j_link_return(&q,n);
    // Relative offsets within the fallback survive moving it as a unit.
    // Keep PC sampling metadata aligned with the copied grant checks.
    if (q.guards) {
#ifndef RPC_BASE78
        if (rpc_profile79) j_misses79(&q,p.checks);
        else
#endif
            for (unsigned i=0;i<q.guards;++i) j_patch(&q,q.guard[i]&65535);
        if (q.at+e->at>J_WORDS) return;
        for (unsigned i=0;i<e->at;++i) {
            if (e->check[i>>4]&(1u<<(i&15))) q.check[q.at>>4]|=1u<<(q.at&15);
            je(&q,e->code[i]);
        }
    }
    memcpy(e->check,q.check,sizeof q.check);
    memcpy(e->code,q.code,q.at*sizeof(uint32_t));
    e->at=q.at;
#ifndef RPC_BASE78
    rpc_products79+=p.products;
    rpc_calls79+=p.calls;
#endif
#if defined(RPC_V81) && !defined(RPC_NO_INDEX81)
    if (p.stride) ++rpc_indexed81;
#endif
    ++rpc_loops78;
    if (p.read) ++rpc_loads78;
}
#endif
