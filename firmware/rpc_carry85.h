// SPDX-License-Identifier: GPL-2.0-only
// These edges have a single entry inside an already validated body.
// In particular no linked target ever inherits another slot's cache.
static unsigned j_carry85(struct j_emit *e,uint32_t op,unsigned n,uint32_t pc)
{
    unsigned cc=op>>28, kind=(op>>24)&15;
    if (cc==15) return 0;
    if (cc!=14 && (kind==11 || kind==15)) {
        // BLcc / SWIcc. Only the taken arm must materialise the prefix.
        // The fall-through keeps its guest operands, PC delay and NZCV.
        // The split is fully local even in a shortened copy of the body.
        j_restore(e);
        unsigned skip=e->at;
        je(e,((cc^1)<<28)|0x0a000000);
        unsigned saved[(offsetof(struct j_emit,guards)-offsetof(struct j_emit,forwarded))/sizeof(unsigned)];
        memcpy(saved,(char *)e+offsetof(struct j_emit,forwarded),sizeof saved);
        j_commit(e,0);
        if (kind==11) {
            // Use the ordinary BL emitter for the exact LR (including
            // NZCV in 26-bit mode) and the two-stage PC wrap.
            j_one(e,(op&0x0fffffffu)|0xe0000000u,n,pc,0);
            j_link_return(e,n+1);
        } else {
            // Stop BEFORE the SWI. j_finish routes this guard through
            // the usual live opcode, predicate and event checks.
            e->taken_swi|=1u<<n;
            j_guard(e,14,n);
        }
        j_patch(e,skip);
        memcpy((char *)e+offsetof(struct j_emit,forwarded),saved,sizeof saved);
    } else if ((op&0x0f3f0000u)==0x051f0000u && ((op>>12)&15)!=15) {
        // A PC literal immediately before or after a branch need not
        // spill the register cache. Only use the live fetch backing r1
        // when j_one's literal load would use that same grant.
        uint32_t va=(pc+8)&(e->psr==4 ? 0x03fffffcu : 0xfffffffcu);
        va+=(op&(1u<<23)) ? op&4095u : 0u-(op&4095u);
        if ((pc^va)>=1024) return 0;
        if (cc!=14) j_restore(e);
        unsigned busy=0, rd=j_reg(e,(op>>12)&15,cc!=14,&busy);
        unsigned pred=op&0xf0000000;
        if (op&(1u<<22)) je(e,pred|0x05d10000|(rd<<12)|(va&1023));
        else {
            je(e,pred|0x05910000|(rd<<12)|(va&1020));
            if (va&3) je(e,pred|0x01a00060|(rd<<12)|((va&3)<<10)|rd);
        }
        e->dirty|=1u<<rd;
    } else return 0;
    e->pending+=4;
    ++rpc_batch.carry85;
    rpc_batch.flags85+=e->flags;
    return 1;
}
