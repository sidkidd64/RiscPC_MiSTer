// SPDX-License-Identifier: GPL-2.0-only
// A single entry per size class. Execute a common straight prefix once
// and select a complete tail with the actual remaining budget. The tail
// includes its own register spills, pending PC and exact prefix return.
// Full-size bodies, validation, links and the chain ABI are unchanged.
struct j_split86 { unsigned words,save; };

// Called only by the outer compiler. r12 may be a fifth operand *inside*
// j_register81, never at this boundary. Guard retries and branch targets
// must not straddle the split. Do not clobber any live NZCV or operand.
static inline struct j_split86 j_split86(const struct j_emit *e)
{
    struct j_split86 split={0};
    if (e->guards || e->targets || e->folds79 || e->at<4 || e->at>40)
        return split;
    for (unsigned i=0;i<e->at;i++)
        if (((e->code[i]>>25)&7)==5) return split;
    if (e->flags) {
        for (unsigned r=6;r<=9;r++)
            if (!e->owner[r] && r!=8) { split.save=r; break; }
        if (!split.save) return split;
    } else if (e->apsr) split.save=e->psr;
    split.words=e->at;
    return split;
}

// New cuts may only supplement the existing 4..7, 8..11 and 12/16 cuts.
// Never ask for a cut in a fused sequence. Do not even build the extra
// copies for an owner that cannot share code.
static inline unsigned j_extra86(const struct j_split86 split[2],
                                unsigned n,unsigned at)
{
    if (n<5 || n>11 || n==8 || at>48 || !split[(n>>2)-1].words)
        return J_CUTS82;
    return J_NORMAL82+n-5-(n>8);
}

static __attribute__((noinline,cold,section("rpc_build"))) unsigned j_pack86(
        struct j_emit *part,const unsigned *cut,unsigned n,unsigned cells,
        unsigned which,struct j_split86 split)
{
    if (!split.words) return 0;
    unsigned order[6],count=1;
    order[0]=which;
    for (unsigned i=J_NORMAL82+3*which;i<J_NORMAL82+3*(which+1);i++)
        if (cut[i] && cut[i]<n) order[count++]=i;
    if (count==1) return 0;
    unsigned added=count-1;
    if (which)
        for (unsigned k=2;k<J_NORMAL82;k++)
            if (cut[k] && cut[k]<n) order[count++]=k;
    struct j_emit *d=part+which;
    unsigned word=J_UNIT/4,base=(d->at+word-1)/word;
    // At most one extra cell per new cut. If larger forms
    // already existed, preserve 82's five-cell limit. Fall back intact
    // when sharing would lose ANY previously available boundary.
    unsigned cap=which && cut[2] ? 5 : added;
    unsigned limit=(base+cap<cells ? base+cap : cells)*word;
    unsigned pos=split.words+(split.save>5)+1+2*(count-1),entry[6];
    for (unsigned i=0;i<count;i++) {
        const struct j_emit *s=part+order[i];
        if (s->guards || s->at<=split.words ||
            memcmp(d->code,s->code,split.words*sizeof(uint32_t))) return 0;
        entry[i]=pos;
        pos+=s->at-split.words+!!split.save;
        if (pos>limit || pos>J_WORDS) return 0;
    }
    // Guard-free, so no outstanding grant marks can need relocation.
    // The emitters may contain local branches strictly within a tail.
    // Moving that entire tail by the same amount preserves displacements.
    for (unsigned i=0;i<count;i++) {
        const struct j_emit *s=part+order[i];
        unsigned a=entry[i];
        memmove(d->code+a+!!split.save,s->code+split.words,
                (s->at-split.words)*sizeof(uint32_t));
        if (split.save) d->code[a]=0xe128f000|split.save; // MSR APSR_nzcvq,Rm
    }
    d->at=split.words;
    if (split.save>5) je(d,0xe10f0000|(split.save<<12)); // MRS spare,APSR
    je(d,0xe6efc07b); // UXTB r12,r11
    for (unsigned i=count-1;i;i--) {
        je(d,0xe35c0000|cut[order[i]]);
        unsigned delta=entry[i]-d->at-2;
        je(d,0x2a000000|delta); // BHS
    }
    d->at=pos;
    ++rpc_batch.compact86;
    if (which || rpc_stream_active) rpc_batch.extra86+=added;
    return (pos+word-1)/word;
}
