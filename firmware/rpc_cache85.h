// SPDX-License-Identifier: GPL-2.0-only
// Two independent second chances per sampled source. Set replacement
// consumes bit 0, RX page recycling consumes bit 1. Sampling runs after
// the native chain returns, so ordinary links and C hits remain read-only.
// The marks have no authority over a key, a mapping or an RX address.
static uint8_t j_recent85[J_SLOTS];

static inline void j_sample85(unsigned slot)
{
    j_recent85[slot]=3;
}

// Called only on a four-way miss. An empty or deferred entry always
// wins. Otherwise leave the round-robin policy for cold/warming slots
// intact and give a recently executed published body one extra turn.
static unsigned j_victim85(unsigned set,unsigned first)
{
    unsigned base=set*J_WAYS;
    for (unsigned i=0;i<J_WAYS;++i) {
        unsigned way=(first+i)&(J_WAYS-1);
        const struct j_block *b=&j_cache[base+way];
        if (!b->count && (!b->key || b->heat>=J_HEAT)) return way;
    }
    for (unsigned i=0;i<J_WAYS;++i) {
        unsigned way=(first+i)&(J_WAYS-1);
        unsigned slot=base+way;
        if (!(j_recent85[slot]&1u) || !j_cache[slot].count) {
            rpc_batch.reuse85+=i;
            return way;
        }
        j_recent85[slot]&=~1u;
    }
    // On an entirely hot set keep the oldest victim, with no bias for
    // any particular way. Only count actual skips in the mixed case.
    return first;
}

// A slot may appear in multiple old owner lists after a conflict or
// rebuild. Only consume marks for *current* owners of this exact page.
// Leave the whole RX page untouched if we choose a different victim.
// The fourth page is unconditional, bounding latency even in a full pool.
static unsigned j_recycle85(unsigned page)
{
    for (unsigned pass=0;pass<3;++pass) {
        const struct j_page *p=&j_pages[page];
        unsigned hot=0;
        for (unsigned i=0;i<p->used;++i) {
            unsigned slot=p->slot[i];
            const struct j_block *b=&j_cache[slot];
            if ((j_recent85[slot]&2u) && b->count && b->cell/J_PER_PAGE==page) {
                j_recent85[slot]&=~2u;
                hot=1;
            }
        }
        if (!hot) break;
        ++rpc_batch.avoid85;
        page=(page+1)%J_PAGES;
    }
    return page;
}
