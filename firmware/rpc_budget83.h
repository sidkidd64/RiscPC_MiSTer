// SPDX-License-Identifier: GPL-2.0-only
// Read the unused instruction allowance from the low byte returned by
// j_chain. This measures the final completed short form, not the length
// of the whole chain. No instruction reads or changes to the dispatcher.
struct rpc_budget83 {
    unsigned long long four[5],tail[4],five_seven,planned[3],missing;
};

static inline void rpc_budget_count83(struct rpc_budget83 *b,unsigned kind,
                                      unsigned n,unsigned left)
{
    if (left>255) { ++b->missing; return; }
    if (kind==EXIT_SHORT81) {
        ++b->tail[left<2 ? left : left<4 ? 2 : 3];
        if (n==4) ++b->four[left<4 ? left : 4];
        else if (n>=5 && n<=7) ++b->five_seven;
    } else if (kind==EXIT_HANDOFF81) ++b->planned[left<2 ? left : 2];
}

// Reuse the v81 random sample and its bounded candidate table. Each
// scope has separate storage, including when scene and stream overlap.
// A slot is initialised on assignment, so ordinary runs touch no table.
static struct rpc_hit83 {
    unsigned hits,partial,four,four_spare,planned,guard,tail[4];
} rpc_hot83[3][512];

static inline void rpc_hot_count83(struct rpc_hit83 *h,int reset,
                                   unsigned kind,unsigned n,unsigned left)
{
    if (reset) *h=(struct rpc_hit83){0};
    if (left>255) return;
    ++h->hits;
    ++h->tail[left<2 ? left : left<4 ? 2 : 3];
    if (kind==EXIT_SHORT81) {
        ++h->partial;
        if (n==4) { ++h->four; h->four_spare+=left!=0; }
    } else if (kind==EXIT_HANDOFF81) ++h->planned;
    else if (kind==EXIT_GUARD81) ++h->guard;
}

static void rpc_budget_print83(const char *scope,unsigned valid,
                               const struct rpc_budget83 *end,
                               const struct rpc_budget83 *base,
                               uint32_t pc,const struct rpc_hit83 *h)
{
    unsigned ok=valid && end->missing==base->missing;
#define RPC_DELTA83(x) (end->x-base->x)
    // short* partitions Exit81.short by remaining budget and plan*
    // partitions Exit81.planned. The four* fields are a subset of short*.
    printf("Budget83 scope=%s valid=%u short0=%llu short1=%llu short23=%llu short4plus=%llu "
           "four0=%llu four1=%llu four2=%llu four3=%llu four4plus=%llu "
           "cuts5to7=%llu plan0=%llu plan1=%llu plan2plus=%llu\n",
           scope,ok,RPC_DELTA83(tail[0]),RPC_DELTA83(tail[1]),
           RPC_DELTA83(tail[2]),RPC_DELTA83(tail[3]),
           RPC_DELTA83(four[0]),RPC_DELTA83(four[1]),RPC_DELTA83(four[2]),
           RPC_DELTA83(four[3]),RPC_DELTA83(four[4]),RPC_DELTA83(five_seven),
           RPC_DELTA83(planned[0]),RPC_DELTA83(planned[1]),RPC_DELTA83(planned[2]));
#undef RPC_DELTA83
    // Only the retained observations of Exit81.next_pc are classified.
    // No collision is ascribed to that PC. A prior evicted run of this
    // PC is not recovered and retained is not a dynamic execution count.
    if (h) printf("Hot83 scope=%s valid=%u next_pc=%08x retained=%u short=%u "
                  "four=%u four_spare=%u planned=%u guard=%u other=%u "
                  "left0=%u left1=%u left23=%u left4plus=%u\n",
                  scope,ok,pc,h->hits,h->partial,h->four,h->four_spare,h->planned,
                  h->guard,h->hits-h->partial-h->planned-h->guard,
                  h->tail[0],h->tail[1],h->tail[2],h->tail[3]);
}
