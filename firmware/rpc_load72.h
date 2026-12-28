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

// Low-resolution indexed graphics can be busy with silent or low-rate
// DMA and never enter stream mode. Give new blocks compact recoveries
// without switching the grant policy or evicting code on a mode change.
// Existing blocks remain safe in every resolution. A real stream-policy
// transition still revokes all blocks and grants in rpc_stream_mode().
unsigned rpc_fast88,rpc_refill88,rpc_read_hits89;

// Enter after both read ways missed. PEEK rejects devices and faults
// before any change, including the guest fault registers. Commit the
// table protection before publishing any successful read grant.
// The same permissions cover every byte of the aligned 1 KiB quarter.
// The emitter retains the original address.
__attribute__((noipa,used,externally_visible,section("rpc_memory_pc")))
uint32_t *rpc_read_page88(uint32_t tag)
{
    if (rpc_stream_active || rpc_batch.reference || (arm.event&0x40) ||
        tag!=rpc_tag(tag)) return NULL;
    uint32_t va=tag&~1023u,pa;
#ifndef RPC_NO_READ89
    // An independent fold keeps e.g. three colliding data sources from
    // immediately evicting each other here as well. Never cache bytes.
    unsigned slot=((va>>10)^(va>>18)) & (RPC_GRANTS-1);
    struct rpc_spare89 *s=&rpc_spares89[slot];
    if (s->tag==tag && s->epoch==rpc_epoch89) {
        ++rpc_read_hits89;
        pa=s->pa;
        // Keep two native hits hot in a three-source loop. If the
        // working set changes, restore the third to native execution
        // after at most eight helper calls, without a new walk.
        if (++s->uses<8) {
            ++rpc_refill88;
            return word(pa,0);
        }
    } else {
        pa=walk89(va,PEEK,memmode,1);
        if (!plain_memory(pa)) return NULL;
    }
    uint32_t *base=mapped_access89(va,1,&pa,1);
    if (!base || rpc_entry(va,1)->tag!=tag) return NULL;
    *s=(struct rpc_spare89){tag,pa,rpc_epoch89,0};
#else
    if (!plain_memory(physical(va,PEEK))) return NULL;
    uint32_t *base=mapped_word(va,1,&pa);
    if (!base || rpc_entry(va,1)->tag!=tag) return NULL;
#endif
    ++rpc_refill88;
    return base;
}

// A write miss never walks page tables here. Only a matching tracked
// primary grant can reach the existing VRAM helpers. They reject RAM,
// watched or table pages and transfers crossing a permission quarter.
// The emitter has committed r0..r14 but not the base writeback or PC.
__attribute__((noipa,used,externally_visible))
unsigned rpc_store_page88(uint32_t va,const uint32_t *fetch,
                          uint32_t site,unsigned source)
{
    const struct mapping *m=rpc_entry(va,2);
    if (rpc_stream_active || rpc_batch.reference || (arm.event&0x40) ||
        m->tag!=(rpc_tag(va)|RPC_TRACKED) || m->base==fetch) return 0;
    if (source>=0x8000) {
        unsigned rd=(source-0x8000)>>1;
        if (rd>=15) return 0;
        return rpc_pixel_write(m->base,va,arm.reg[rd],site|(source&1u));
    }
#ifdef RPC_STM80
    return rpc_stm_page80(source,va,site,m->base);
#else
    return 0;
#endif
}
