// SPDX-License-Identifier: GPL-2.0-only
// Only emit a predicated join when the skipped instructions cannot
// fault, change control flow or kill the predicate before its final use.
// Consume the target too: both paths then have the same last retired PC.
extern unsigned rpc_joins79,rpc_products79,rpc_calls79;
static unsigned j_join79(struct j_emit *e,const uint32_t *src,unsigned n,
                         unsigned offset,uint32_t pc)
{
    unsigned skip=(src[0]&0xffffff)+1, count=skip+2;
    if (skip>3 || n+count>J_MAX || offset+count>254) return 0;
    for (unsigned i=1;i<count;++i) {
        uint32_t op=src[i];
        unsigned rn=(op>>16)&15, rd=(op>>12)&15, fn=(op>>21)&15;
        if ((op>>26)!=0x38 || rn==15 || rd==15 ||
            (i<skip && (op&(1u<<20))) ||
            (!(op&(1u<<25)) && ((op&0x90)==0x90 || (op&15)==15 ||
                ((op&16) && ((op>>8)&15)==15))) ||
            ((fn==13 || fn==15) && rn) ||
            (fn>=8 && fn<=11 && (!(op&(1u<<20)) || rd))) return 0;
    }
    unsigned cc=src[0]>>28;
    e->folds79|=1u<<n;
    e->starts[n]=e->at;
    e->path[n]=pc;
    j_restore(e);
    if (!e->pending) e->owner[8]=e->forwarded;
    je(e,(cc<<28)|0x028bb000|skip); // ADDcc r11,r11,#skipped
    e->pending+=4;
    for (unsigned i=1;i<count;++i) {
        e->starts[n+i]=e->at;
        e->path[n+i]=pc+4*i;
        j_alu(e,i<=skip ? (src[i]&0x0fffffff)|((cc^1)<<28) : src[i],n+i);
    }
    ++rpc_joins79;
    return count;
}

// R4 stays at the pipelined entry PC. Reconstruct the full Rm (or LR)
// in a register from the same grant, including the current 26-bit NZCV.
static void j_value79(struct j_emit *q,unsigned dst,int delta,unsigned merge)
{
    unsigned src=4;
    if (merge) {
        je(q,0xe10fc000); // MRS r12,APSR
        je(q,0xe7dbc014); // BFI r12,r4,#0,#28
        src=12;
    }
    je(q,(delta<0 ? 0xe2400f00:0xe2800f00)|(src<<16)|(dst<<12)|
         ((unsigned)(delta<0 ? -delta:delta)>>2));
}

// Only Profile79 emits the following code. No live guest values in
// r6-r9 here. Counters have one writer, sampled between guest slices.
static void j_inc79(struct j_emit *q,unsigned offset,unsigned one)
{
    unsigned off=((offset&240)<<4)|(offset&15);
    je(q,0xe1c960d0|off);                   // LDRD r6,r7,[r9,#off]
    je(q,one ? 0xe2966001 : 0xe096600c);   // ADDS r6,r6,#1 or r12
    je(q,0xe2a77000);                       // ADC r7,r7,#0
    je(q,0xe1c960f0|off);                   // STRD r6,r7,[r9,#off]
}
#define J_COUNT79(q,field,one) j_inc79(q,offsetof(struct rpc_count79,field),one)
static void j_meter79(struct j_emit *q,unsigned n,unsigned conditional,unsigned indexed)
{
    je(q,0xe8bd0300); // POP {r8,r9}: initial budget and padding
    j_li(q,9,(uintptr_t)&rpc_counts79);
    J_COUNT79(q,entries,1);
    if (conditional) {
        je(q,0xe1a0cf2b); // MOV r12,r11,LSR #30
        J_COUNT79(q,fall,0);
    }
    if (indexed) {
        je(q,0xe7e0cedb); // UBFX r12,r11,#29,#1: recheck data grant
        J_COUNT79(q,boundary,0);
    }
    je(q,0xe7e7c85b); // UBFX r12,r11,#16,#8
    J_COUNT79(q,laps,0);
    if (indexed) J_COUNT79(q,indexed_laps,0);
    je(q,0xe6ffb07b); // UXTH r11,r11: original chain ABI
    je(q,0xe048c00b); // SUB r12,r8,r11: debits minus all refunds
    je(q,0xe28cc000|n); // ADD r12,r12,#n: include last lap
    J_COUNT79(q,words,0);
}
static void j_misses79(struct j_emit *q,unsigned checks)
{
    unsigned skip=0;
    if (checks) {
        for (unsigned i=0;i<checks;++i) j_patch(q,q->guard[i]&65535);
        j_li(q,9,(uintptr_t)&rpc_counts79);
        J_COUNT79(q,targets,1);
        if (checks<q->guards) { skip=q->at; je(q,0xea000000); }
    }
    if (checks<q->guards) {
        for (unsigned i=checks;i<q->guards;++i) j_patch(q,q->guard[i]&65535);
        j_li(q,9,(uintptr_t)&rpc_counts79);
        J_COUNT79(q,reads,1);
    }
    if (skip) j_patch(q,skip);
}
#undef J_COUNT79
