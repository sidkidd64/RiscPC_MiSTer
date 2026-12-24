// SPDX-License-Identifier: GPL-2.0-only
// Read-only Risc PC diagnostic. Acorn PRM ch.103 gives the 33..44 MiB
// window, ch.16 explains the classic Heap descriptor. This is a layout
// check for the matching ROM, never an assumption for guest execution.
#ifndef RPC_RMA_H
#define RPC_RMA_H
struct rpc_rma_info {
    uint32_t size, free_bytes, largest, holes, tail;
    const char *status;
};

// Each request lies within one 1 KiB permission quarter (16 bytes at
// offset 0, an 8-aligned pair, or the last word). No cached grants, MMIO,
// fault delivery or changes to the current privilege level.
static const uint32_t *rpc_rma_words(uint32_t offset)
{
    uint32_t pa=physical(33*MIB+offset,PEEK);
    if (pa-RAM>=rpc_ram_bytes) return NULL;
    return main_ram+(pa-RAM)/4;
}

static int rpc_rma_measure(struct rpc_rma_info *out)
{
    *out=(struct rpc_rma_info){.status="mmu"};
    if (!mmu || !main_ram) return 0;
    const uint32_t *h=rpc_rma_words(0);
    if (!h) { out->status="unmapped"; return 0; }
    if (h[0]!=0x70616548u) { out->status="signature"; return 0; }
    uint32_t link=h[1], top=h[2], size=h[3];
    if (top<16 || size<24 || size>11*MIB || top>size || ((top|size)&7)) {
        out->status="bounds"; return 0;
    }
    if (!rpc_rma_words(size-4)) { out->status="unmapped"; return 0; }
    // OS_Heap 1 counts unused tail plus all free spans. Each link is
    // relative to the link word itself. The first is in the descriptor.
    uint32_t at=4, minimum=16, holes=0, total=size-top, largest=total;
    while (link) {
        if (holes>=4096) { out->status="limit"; return 0; }
        if (link>top-at || at+link<minimum || ((at+link)&7) ||
            top-(at+link)<8) { out->status="link"; return 0; }
        at+=link;
        const uint32_t *node=rpc_rma_words(at);
        if (!node) { out->status="unmapped"; return 0; }
        uint32_t bytes=node[1];
        if (bytes<8 || (bytes&7) || bytes>top-at) {
            out->status="block"; return 0;
        }
        minimum=at+bytes; // no overlapping free spans
        total+=bytes;
        if (largest<bytes) largest=bytes;
        holes++;
        link=node[0];
    }
    // A single new claim must also fit its four-byte allocation header.
    *out=(struct rpc_rma_info){size,total,largest ? largest-4 : 0,holes,size-top,"ok"};
    return 1;
}
#endif
