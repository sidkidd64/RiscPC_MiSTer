// SPDX-License-Identifier: GPL-2.0-only
// Only the first single LDR, LDRB or LDRSH in a stream block may use
// this helper. The emitter has not yet retired the instruction or written
// the base. r12 supplied the exact 1 KiB VA quarter and privilege tag.
// Never use a guest PC here: a chain can still have the prior PC in RAM.
__attribute__((noipa,used))
uint32_t *rpc_stream_read_page(uint32_t tag)
{
    if (!rpc_stream_load || !rpc_stream_active || (arm.event&0x40) ||
        tag!=rpc_tag(tag)) return NULL;
    uint32_t va=tag&~1023u;
    struct mapping *m=rpc_entry(va,1);
#ifdef RPC_READ_WAY
    // A shadow for *this* stream entry path only. Ordinary stream
    // reads still check one row. A conflicting scalar read cannot
    // discard the grant saved here. CP15, descriptor writes and policy
    // changes clear all rows of both banks before further execution.
    struct mapping *shadow=rpc_entry(va,RPC_READ_WAY);
    if (shadow->tag==tag) {
        ++rpc_stream_hits;
        return shadow->base;
    }
#endif
    // An abort needs the original VA, guest PC and live opcode. Reject
    // faults, devices and gaps without filling anything or raising an
    // exception. The second walk marks descriptors through the regular
    // path. The permission and mapping cannot change between walks.
    if (!plain_memory(physical(va,PEEK))) return NULL;
    uint32_t pa;
    uint32_t *base=mapped_word(va,1,&pa);
    if (!base || m->tag!=tag) return NULL;
#ifdef RPC_READ_WAY
    *shadow=*m;
    mapped_pa[memmode][RPC_READ_WAY][shadow-mappings[RPC_READ_WAY]]=pa;
#endif
    ++rpc_stream_hits;
    return base;
}
