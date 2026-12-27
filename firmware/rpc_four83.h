// SPDX-License-Identifier: GPL-2.0-only
// The small entry already accepts a four-word budget. If the owner
// has other safe cuts before word eight, retire the best fitting one
// under the same translation and fetch checks. Unlike an extra link,
// this cannot displace the owner's hot successor or change its hints.
#if defined(RPC_V83) && !defined(RPC_NO_FOUR83)
static __attribute__((noinline,cold,section("rpc_build"))) unsigned j_pack83(
        struct j_emit *part,const unsigned *cut,unsigned n,unsigned free_cells)
{
    const unsigned words=J_UNIT/4;
    struct j_emit *dst=part;
    unsigned base=(dst->at+words-1)/words;
    unsigned limit=(base+(free_cells<5 ? free_cells : 5))*words;
    unsigned pos=dst->at+1, count=0, selected[3];
    for (unsigned k=J_NORMAL82;k<J_FOUR_END83;++k) {
        if (!cut[k] || cut[k]>=n) continue;
        unsigned needed=pos+2+part[k].at;
        if (needed>limit || needed>J_WORDS) continue;
        selected[count++]=k;
        pos=needed;
    }
    if (!count) return 0;
    // Complete copies keep every local branch, condition-code restore
    // and slow-return displacement. The common selector only uses r12
    // and host flags, both dead on entry. r11's upper byte counts hops.
    unsigned start[3],head=1+2*count;
    uint16_t check[(J_WORDS+15)/16]={0};
    pos=head;
    for (unsigned i=0;i<=count;++i) {
        const struct j_emit *s=i ? part+selected[i-1] : dst;
        if (i) start[i-1]=pos;
        memmove(dst->code+pos,s->code,s->at*sizeof(*s->code));
        for (unsigned j=0;j<s->at;++j,++pos)
            if (s->check[j>>4]&(1u<<(j&15))) check[pos>>4]|=1u<<(pos&15);
    }
    memcpy(dst->check,check,sizeof check);
    dst->at=0;
    je(dst,0xe6efc07b);                     // UXTB r12,r11
    while (count) {
        unsigned i=--count;
        je(dst,0xe35c0000|cut[selected[i]]); // CMP r12,#length
        unsigned delta=start[i]-dst->at-2;
        je(dst,0x2a000000|delta);           // BHS
    }
    dst->at=pos;
    return (pos+words-1)/words-base;
}
#endif
