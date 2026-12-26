// SPDX-License-Identifier: GPL-2.0-only
// Stream diagnostics only. A sampled exit's live instruction and target
// must be correlated before any writeback. PEEK never fills a grant,
// claims a descriptor, invokes MMIO or updates an architectural fault.
enum rpc_store_cause { RPC_ST_RAM_MISS, RPC_ST_CONFLICT, RPC_ST_ALIAS, RPC_ST_VRAM,
    RPC_ST_TABLE, RPC_ST_WATCH, RPC_ST_EXPIRED, RPC_ST_OTHER, RPC_ST_UNKNOWN, RPC_ST_COUNT };
static const char *const rpc_store_label[RPC_ST_COUNT]={
    "ram_miss","conflict","alias","vram","table","watch","expired","nonram","unknown"
};
struct rpc_store_stat {
    unsigned samples, single, byte, count[RPC_ST_COUNT];
    struct { unsigned pc, cause, n; } sites[64];
    unsigned used, overflow;
};
static struct rpc_store_stat store_stats;

static unsigned store_cause(uint32_t pc,uint32_t opcode)
{
    uint32_t va,wb;
    if (!rpc_store_operand(opcode,&va,&wb)) return RPC_ST_UNKNOWN;
    const struct mapping *m=rpc_entry(va,2);
    unsigned tag=rpc_tag(va), hit=(m->tag&~RPC_TRACKED)==tag;
    uint32_t pa=hit ? mapped_pa[memmode][2][m-mappings[2]] : physical(va,PEEK);
    if (pa==UINT32_MAX) return RPC_ST_UNKNOWN;
    if (pa-VRAM<16*MIB) {
        unsigned flags=table_used[backing_page(pa)];
        return (flags&1u) ? RPC_ST_TABLE : flags ? RPC_ST_WATCH : RPC_ST_VRAM;
    }
    if (pa-RAM>=rpc_ram_bytes) return RPC_ST_OTHER;
    if (table_used[backing_page(pa)]) return RPC_ST_TABLE;
    if (watched[backing_page(pa)]) return RPC_ST_WATCH;
    if (hit && (m->tag&RPC_TRACKED)) return RPC_ST_EXPIRED;
    const struct mapping *fetch=rpc_entry(pc,0);
    uint32_t *base=main_ram+((pa-RAM)&~1023u)/4;
    if (fetch->tag==rpc_tag(pc) && fetch->base==base) return RPC_ST_ALIAS;
    if (!hit && rpc_entry(va,RPC_WRITE_WAY)->tag!=tag)
        return m->tag&2 ? RPC_ST_CONFLICT : RPC_ST_RAM_MISS;
    // A grouped store can leave for a span or a different address in
    // the same group. The first guest store alone cannot prove why.
    return RPC_ST_UNKNOWN;
}

void rpc_sample_store(uint32_t pc,uint32_t opcode,unsigned single)
{
    unsigned cause=store_cause(pc,opcode);
    struct rpc_store_stat *s=&store_stats;
    ++s->samples;
    s->single+=single;
    s->byte+=(opcode>>22)&1;
    ++s->count[cause];
    for (unsigned i=0;i<s->used;i++) {
        if (s->sites[i].pc==pc && s->sites[i].cause==cause) {
            ++s->sites[i].n;
            return;
        }
    }
    if (s->used==64) { ++s->overflow; return; }
    unsigned i=s->used++;
    s->sites[i].pc=pc;
    s->sites[i].cause=cause;
    s->sites[i].n=1;
}
static void store_report(unsigned vram,unsigned alias)
{
    struct rpc_store_stat *s=&store_stats;
    printf("JIT stores fast_vram=%u fast_alias=%u samples=%u single=%u byte=%u",
           vram,alias,s->samples,s->single,s->byte);
    for (unsigned i=0;i<RPC_ST_COUNT;i++) printf(" %s=%u",rpc_store_label[i],s->count[i]);
    unsigned top=0;
    for (unsigned i=1;i<s->used;i++)
        if (s->sites[i].n>s->sites[top].n) top=i;
    if (s->used) printf(" top_pc=%08x top_class=%s top_n=%u",s->sites[top].pc,
                        rpc_store_label[s->sites[top].cause],s->sites[top].n);
    printf(" overflow=%u\n",s->overflow);
}
