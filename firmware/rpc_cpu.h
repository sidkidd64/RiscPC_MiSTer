// SPDX-License-Identifier: GPL-2.0-only
// Used by the live SA-110 interpreter and its host. The tracer uses the
// unmodified RPCEmu instruction hook.
#ifndef RPC_CPU_H
#define RPC_CPU_H

struct rpc_batch {
    unsigned long long completed;
    unsigned done;
    unsigned trace, boundary;
};
extern struct rpc_batch rpc_batch;
extern unsigned current, last_op;
extern void rpc_boundary(uint32_t pc, uint32_t op, unsigned cycle);

static inline void rpc_instruction(uint32_t pc, uint32_t op, unsigned cycle)
{
    // arm_exec is exactly 200 steps. Tick the 2 MHz boot clock before
    // instructions 101, 201, 301 ... and retain exact stop/exception PCs.
    if (__builtin_expect(cycle >= rpc_batch.boundary, 0))
        rpc_boundary(pc, op, cycle);
    current = pc;
    last_op = op;
    rpc_batch.done = cycle + 1;
}

static inline void rpc_batch_end(void)
{
    rpc_batch.completed += 200;
    rpc_batch.done = rpc_batch.boundary = 0;
}

struct mapping {
    uint32_t tag, pa;
    uint32_t *base;
};
extern struct mapping mappings[3][64];
extern uint8_t table_used[];

static inline struct mapping *rpc_entry(uint32_t va, unsigned kind)
{
    // Equal offsets in different 64 KiB regions (e.g. code, stack and
    // workspace) need not evict each other. Tags still check the full VA.
    return &mappings[kind][((va >> 10) ^ (va >> 16)) & 63];
}

static inline uint32_t rpc_tag(uint32_t va)
{
    return (va & ~1023u) | 2u | !!memmode; // bit 1 = valid
}

// In the hottest LDR/STR paths avoid a call for scalar RAM transfers.
// Device registers never populate a cache entry. Keep VRAM and translation
// table stores on the original path so writes remain observable.
static inline uint32_t *rpc_scalar(uint32_t va, unsigned kind)
{
    struct mapping *m = rpc_entry(va, kind);
    if (m->tag != rpc_tag(va)) return NULL;
    if (kind == 2 && (m->pa < 0x10000000u || table_used[(m->pa - 0x10000000u) >> 10]))
        return NULL;
    return m->base + ((va >> 2) & 255);
}

static inline uint32_t rpc_read32(uint32_t va)
{
    uint32_t *p = rpc_scalar(va, 1);
    return p ? *p : readmemfl(va);
}

static inline uint32_t rpc_read8(uint32_t va)
{
    uint32_t *p = rpc_scalar(va, 1);
    return p ? ((uint8_t *)p)[va & 3] : readmemfb(va);
}

static inline void rpc_write32(uint32_t va, uint32_t v)
{
    uint32_t *p = rpc_scalar(va, 2);
    if (p) *p = v;
    else writememfl(va, v);
}

static inline void rpc_write8(uint32_t va, uint8_t v)
{
    uint32_t *p = rpc_scalar(va, 2);
    if (p) ((uint8_t *)p)[va & 3] = v;
    else writememfb(va, v);
}

// One grant covers a whole LDM/STM within a 1 KiB AP quarter. Keep the
// upstream path for device registers, descriptor writes, stores into VRAM,
// cross-quarter accesses and aborts. The register order and writeback order
// below match RPCEmu's arm_common.c for the SA-110.
static inline int rpc_multiple(uint32_t opcode, uint32_t address, uint32_t writeback)
{
    uint32_t addr = address & ~3u, mask = opcode & 0x7fff;
    int load = !!(opcode & (1u << 20));
    int psr = !!(opcode & (1u << 22));
    int pc = !!(opcode & (1u << 15));
    int wb = (opcode & (1u << 21)) && RN != 15;
    if (!mask || (arm.event & 0x40) ||
        (addr & 1023) + arm_ldm_stm_offset(opcode) > 1024) return 0;
    uint32_t *p = rpc_scalar(addr, load ? 1 : 2);
    if (!p) return 0;
    if (load) {
        if (wb) arm.reg[RN] = writeback;
        while (mask) {
            unsigned reg = __builtin_ctz(mask);
            if (psr && !pc) *usrregs[reg] = *p++;
            else arm.reg[reg] = *p++;
            mask &= mask - 1;
        }
        if (pc) {
            if (psr) arm_write_r15(opcode, *p);
            else arm.reg[15] = (arm.reg[15] & ~arm.r15_mask) |
                               ((*p + 4) & arm.r15_mask);
        }
    } else {
        if (!arm.stm_writeback_at_end) return 0;
        while (mask) {
            unsigned reg = __builtin_ctz(mask);
            *p++ = psr ? *usrregs[reg] : arm.reg[reg];
            mask &= mask - 1;
        }
        if (pc) *p = arm.reg[15] + arm.r15_diff;
        if (wb) arm.reg[RN] = writeback;
    }
    return 1;
}

#endif
