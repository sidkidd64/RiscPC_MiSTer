// SPDX-License-Identifier: GPL-2.0-only
// Keep the two existing entry points for the C dispatcher and A32 linker.
// A compact large form can also contain longer, independent copies. Their
// selector reads only the remaining budget in r11's low byte. Never alter
// a running body, borrow a live guest operand, or spend a speculative hop.
#if defined(RPC_V82) && !defined(RPC_NO_SHORT82)
enum { J_NORMAL82=4 };
#else
enum { J_NORMAL82=2 };
#endif
#if defined(RPC_V83) && !defined(RPC_NO_FOUR83)
enum { J_FOUR_END83=J_NORMAL82+3 };
#ifdef RPC_LENGTH86
enum { J_CUTS82=J_FOUR_END83+3 };
#define J_COMPACT86 1
#else
enum { J_CUTS82=J_FOUR_END83 };
#endif
#else
enum { J_CUTS82=J_NORMAL82 };
#endif

// Called only before a complete guest instruction or fused sequence.
// Preserve v81's boundaries at 4..7 and 8..11. Do not select a larger
// copy unless the 8..11 form can act as its fallback.
static inline unsigned j_cut82(const unsigned *cut,unsigned n,unsigned at)
{
    if (n<4 || n>=4*(J_NORMAL82+1) || at>64) return J_CUTS82;
#if defined(RPC_V83) && !defined(RPC_NO_FOUR83)
    // Keep the original small form intact. Capture additional complete
    // boundaries only on the desktop, never inside a fused operation.
    if (n<8 && cut[0] && n>cut[0] && !rpc_stream_active && at<=48)
        return J_NORMAL82+n-5;
#endif
    unsigned k=(n>>2)-1;
    if (cut[k] || (k && n<cut[k-1]+3) || (k>=2 && !cut[1])) return J_CUTS82;
    return k;
}

#if defined(RPC_V82) && !defined(RPC_NO_SHORT82)
// All local branches in a captured copy are PC-relative and all its
// exits return via lr. Pack complete copies, not fragments. Track marked
// grant instructions at their new offsets including any cell crossings.
static __attribute__((noinline,cold,section("rpc_build"))) unsigned j_pack82(
        struct j_emit *part,const unsigned *cut,unsigned n,unsigned cells)
{
    const unsigned words=J_UNIT/4;
    struct j_emit *dst=&part[1];
    unsigned base=(dst->at+words-1)/words;
    // At most five more cells (320 bytes) for this block, still on
    // the same publication page. Neither existing form can be displaced.
    unsigned limit=(base+5<cells ? base+5 : cells)*words;
    unsigned total=dst->at, top=1;
    for (unsigned k=2;k<J_NORMAL82;++k) {
        if (!cut[k] || cut[k]>=n) break;
        unsigned next=total+part[k].at+(k==2 ? 3 : 2);
        if (next>limit || next>J_WORDS) break;
        top=k;
        total=next;
    }
    if (top==1) return base;
    unsigned head=2*top-1, pos=head, entry[J_CUTS82];
    uint16_t check[(J_WORDS+15)/16]={0};
    for (unsigned k=1;k<=top;++k) {
        entry[k]=pos;
        const struct j_emit *src=part+k;
        for (unsigned i=0;i<src->at;++i,++pos)
            if (src->check[i>>4]&(1u<<(i&15))) check[pos>>4]|=1u<<(pos&15);
        memmove(dst->code+entry[k],src->code,src->at*sizeof(uint32_t));
    }
    memcpy(dst->check,check,sizeof check);
    // r12 and host flags are dead on entry. Each copy performs its own
    // first NZCV restore and preserves the exact guest predicate state.
    dst->at=0;
    je(dst,0xe6efc07b);                    // UXTB r12,r11
    for (unsigned k=top;k>1;--k) {
        je(dst,0xe35c0000 | cut[k]);       // CMP r12,#retired
        unsigned delta=entry[k]-dst->at-2;
        je(dst,0x2a000000 | delta);        // BHS matching copy
    }
    dst->at=total;
    return (total+words-1)/words;
}
#endif
