// SPDX-License-Identifier: GPL-2.0-only
// These edges live inside a single publication. They have no external
// entry with stale registers: the normal linker can only enter at the
// owner or one of its complete prefix copies. No change to j_chain's ABI.

// Keep the caller's live registers and arithmetic flags for a local AL BL.
// The link value is the caller's pipelined PC minus four, including the
// live NZCV in 26-bit mode, even when the callee changes them immediately.
// The delayed PC stays in this grant at both ends of the displacement.
static unsigned j_call84(struct j_emit *e,uint32_t op,unsigned n,uint32_t pc)
{
    uint32_t target=pc+8+((int32_t)(op<<8)>>6);
    if ((target^pc)>=1024 || (target&1023)<e->pending ||
        (target&1023)>=1016 || !rpc_edges77()) return 0;
    for (unsigned i=0;i<n;++i) if (e->path[i]==target) return 0;
    unsigned busy=0, lr=j_reg(e,14,0,&busy);
    j_value79(e,lr,(int)e->pending-4,e->psr==4 && e->flags);
    e->dirty|=1u<<lr;
    unsigned words=(target<pc ? pc-target : target-pc)>>2;
    je(e,(target<pc ? 0xe2444f00 : 0xe2844f00)|words);
    ++rpc_batch.call84;
    rpc_batch.flags84+=e->flags;
    return 1;
}

// A forward Bcc over predicated or flag-writing operations cannot simply
// predicate the entire run with the inverted branch condition (j_join79).
// Pin its complete register set BEFORE the split. Both arms then meet with
// the same register map, real NZCV and correct old destinations on a skip.
// There are no stores, faults, PC reads or interrupt points in the gap.
// Consume the first common instruction too, so both paths publish the
// same last guest PC even on a subsequent guard or immediate short return.
static unsigned j_join84(struct j_emit *e,const uint32_t *src,unsigned n,
                         unsigned offset,uint32_t pc,const unsigned *cut)
{
    unsigned skip=(src[0]&0xffffff)+1, count=skip+2;
    if (skip>5 || n+count>J_MAX || offset+count>254 ||
        (!cut[0] && n<8 && n+count>=8) || (!cut[1] && n<12 && n+count>=12))
        return 0;
    unsigned used=0;
    for (unsigned i=1;i<count;++i) {
        uint32_t op=src[i];
        unsigned rn=(op>>16)&15,rd=(op>>12)&15,rm=op&15,fn=(op>>21)&15;
        unsigned unary=fn==13 || fn==15, test=fn>=8 && fn<=11;
        if ((op>>28)==15 || (op&0x0c000000) || rn==15 || rd==15 ||
            (unary && rn) || (test && (!(op&(1u<<20)) || rd)) ||
            (!(op&(1u<<25)) && ((op&16) || rm==15))) return 0;
        if (i>skip) break; // the join may allocate or spill normally
        if (!unary) used|=1u<<rn;
        if (!(op&(1u<<25))) used|=1u<<rm;
        if (!test) used|=1u<<rd;
    }
    if (__builtin_popcount(used)>4) return 0;
    e->path[n]=pc;
    e->starts[n]=e->at;
    if (!e->pending) e->owner[8]=e->forwarded;
    unsigned busy=0;
    for (;used;used&=used-1) j_reg(e,__builtin_ctz(used),1,&busy);
    j_restore(e);
    unsigned cc=src[0]&0xf0000000;
    je(e,cc|0x028bb000|skip); // ADDcc r11,r11,#skipped (no flag change)
    unsigned branch=e->at;
    je(e,cc|0x0a000000);
    e->pending+=4;
    ++rpc_batch.join84;
    rpc_batch.flags84+=e->flags;
    for (unsigned i=1;i<count;++i) {
        if (i>skip) j_patch(e,branch);
        e->path[n+i]=pc+4*i;
        e->starts[n+i]=e->at;
        j_alu(e,src[i],n+i);
    }
    return count;
}
