// SPDX-License-Identifier: GPL-2.0-only
// A return target predictor behind the two direct links. Only the sparse
// recorder learns, never the main link path. It observes BL and returns
// within a single chain. The stack is deliberately local: a switch of
// bank, fault, IRQ, invalidation or gap in sampling cannot join two runs.
// The table is only a guess about a j_cache slot. It carries no grant,
// executable address, instruction or other authority, even after remaps.
_Static_assert(offsetof(struct j_table,return81)==393216 &&
               sizeof(j_table.return81)==1024 &&
               offsetof(struct j_edge80,state)==8 && J_SLOTS==16384,
               "A32 return predictor layout");
struct j_ras81 {
    uint32_t pc[16];
    unsigned depth;
};

static inline unsigned j_bucket81(uint32_t key)
{
    return ((key^(key>>10))>>2)&255;
}

static inline void j_return81(struct j_ras81 *stack,unsigned i,unsigned hops,uint32_t mask)
{
    const struct j_edge80 *ev=&j_edges80[i];
    const struct j_block *b=ev->source;
    unsigned n=ev->result+256, slot=b-j_cache;
    // Bits 31:24 are private to the completed event, never part of r11
    // or the live rollback frame. Both counters exclude a failed last hop.
    unsigned tag=ev->state>>24;
    if (tag) {
        ++rpc_return81[3];
        if (tag==2) ++rpc_return81[4];
    }
    if (!n || n>b->count || !b->trusted) { stack->depth=0; return; }
    unsigned start=b->key&~3u;
    unsigned site=(b->other&J_TRACE) ? j_snapshot[slot][n-1] : start+4*(n-1);
    uint32_t op=b->trusted[(site>>2)&255];
    uint32_t dest=(ev->r15-8)&mask;
    if ((op&0x0f000000)==0x0b000000 && (op>>28)!=15) {
        // Take only observed direct calls. Ignore an ambiguous conditional
        // BL to its own fall-through address.
        if (((site+8+((int32_t)(op<<8)>>6))&mask)!=dest ||
            ((op>>28)!=14 && dest==((site+4)&mask))) return;
        // Discard the old context on overflow rather than wrap back to
        // a stale entry during a long unwind.
        if (stack->depth==16) stack->depth=0;
        stack->pc[stack->depth++]=(site+4)&mask;
        ++rpc_return81[0];
        return;
    }
    // MOV pc,lr, LDM sp{!}, {...,pc} and LDR pc,[sp],#4. Exception
    // returns with S are intentionally excluded. Counts classify only
    // visible last edges, not calls already folded inside a region.
    if ((op>>28)==15 ||
        ((op&0x0fffffff)!=0x01a0f00e && (op&0x0e5f8000)!=0x081d8000 &&
         (op&0x0fffffff)!=0x049df004)) return;
    if ((op>>28)!=14 && dest==((site+4)&mask)) return;
    ++rpc_return81[1];
    if (!stack->depth) return;
    if (stack->pc[--stack->depth]!=dest) { stack->depth=0; return; }
    ++rpc_return81[2];
    if (i+1==hops) return;
    const struct j_block *target=j_edges80[i+1].source;
    uint32_t key=dest|(b->key&3);
    if (target->key!=key || !target->count) return;
    unsigned index=j_bucket81(key);
    // Slot + 1 reserves zero for an empty bucket, including on reset.
    j_table.return81[index]=1+(unsigned)(target-j_cache);
    ++rpc_return81[5];
}
