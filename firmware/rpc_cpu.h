// SPDX-License-Identifier: GPL-2.0-only
// Used by the live SA-110 interpreter and its host. The tracer uses the
// unmodified RPCEmu instruction hook.
#ifndef RPC_CPU_H
#define RPC_CPU_H
#include "cp15.h"
#define RPC_TAIL_HANDOFF 1
#ifndef RPC_BASE85
#define RPC_V86 1
#define RPC_MOTION86 1
#endif
// Updated by emitted code only in an explicitly instrumented process.
// The single guest thread snapshots these at completed slice boundaries.
struct rpc_count79 {
    unsigned long long entries, laps, words, fall, targets, reads;
    unsigned long long boundary, indexed_laps;
};
extern volatile struct rpc_count79 rpc_counts79;
extern unsigned rpc_profile79;
#if defined(__arm__) && !defined(RPC_DISABLE_NATIVE) && !defined(RPC_BASE79) && \
    !defined(RPC_BASE78) && !defined(RPC_CHAIN77) && !defined(RPC_CHAIN76)
#define RPC_HOT80 1
#if !defined(RPC_BASE80)
#define RPC_V81 1
#if !defined(RPC_BASE81)
#define RPC_V82 1
#if !defined(RPC_BASE82)
#define RPC_V83 1
#ifndef RPC_BASE83
#define RPC_V84 1
#ifndef RPC_BASE84
#define RPC_V85 1
#ifndef RPC_NO_CACHE85
#define RPC_CACHE85 1
#endif
#if defined(RPC_V86) && !defined(RPC_ALT86)
#define RPC_DISPATCH86 1
#if !defined(RPC_NO_DISPATCH89) && !defined(RPC_NO_VECTOR83)
#define RPC_DISPATCH89 1
extern unsigned rpc_entries89,rpc_hits89;
#endif
#elif !defined(RPC_NO_DISPATCH85)
#define RPC_DISPATCH85 1
#endif
#if defined(RPC_V86) && !defined(RPC_NO_LENGTH86) && !defined(RPC_NO_SHORT82)
#define RPC_LENGTH86 1
#endif
#ifndef RPC_NO_CARRY85
#define RPC_CARRY85 1
#endif
#endif
#if !defined(RPC_NO_TAIL84) && !defined(RPC_NO_FOUR83) && !defined(RPC_NO_SHORT82)
#define RPC_TAIL84 1
#endif
#endif
#if !defined(RPC_NO_WATCH83) && !defined(RPC_NO_REARM82)
#define RPC_WATCH83 1
#endif
void rpc_record83(unsigned ret, unsigned done, uint32_t next, unsigned left);
#endif
#endif
extern unsigned rpc_indexed81,rpc_wide81,rpc_bad_length81;
extern unsigned rpc_return81[6];
extern unsigned rpc_exitmask81;
void rpc_record81(unsigned ret, unsigned done, uint32_t next);
#endif
#endif
struct rpc_trace_stats80 {
    unsigned samples,edges,untrusted,cross,full,candidates,rebuild,direct,indirect,hit,miss;
#ifdef RPC_V82
    unsigned observed82,tried82,armed82,remap82,rejected82,spent82;
#ifdef RPC_V83
    unsigned vram83,armed83,writes83,detached83,stale83,blocked83,missing83,moved83;
#endif
#endif
};
extern struct rpc_trace_stats80 rpc_trace80;
extern unsigned rpc_profile80;

#define RPC_STATUS_HANDOFF 1
#define RPC_PARTIAL_JIT 1
#define RPC_BOOT_POLL 1
#define RPC_GUARD_HANDOFF 1
#define RPC_CONTROL_HANDOFF 1
#define RPC_TAKEN_SWI 1
#define RPC_USER_MULTI 1
#define RPC_GUARDED_RETURN 1
#define RPC_NATIVE_CONTROL 1
#define RPC_STREAM67 1
#define RPC_STORE68 1
#define RPC_VRAM69 1
// Host policy only. Never change modes in an executing guest slice.
extern unsigned rpc_stream_active;
extern unsigned rpc_stream_stm;
extern unsigned rpc_stream_load, rpc_stream_hits;
extern uint32_t *rpc_stream_read_page(uint32_t tag);
// A compilation preference, not part of the grant or block validity key.
extern unsigned rpc_fast88,rpc_refill88;
extern uint32_t *rpc_read_page88(uint32_t tag);
extern unsigned rpc_store_page88(uint32_t va,const uint32_t *fetch,
                                  uint32_t site,unsigned source);
extern void rpc_stream_mode(unsigned);
extern void rpc_reset_translations(void);
extern unsigned rpc_stream_exits[8];
extern unsigned rpc_stream_empty[4]; // same sample, zero retired: load/store/multi/other

// Only diagnostic metadata, never a source of addresses for execution.
// One bit per emitted A32 word marks a dynamic data grant check.
// Keep 16-bit cells in the fast descriptors and the 64-byte sampling
// granularity. Double the number of W^X pages without widening pointers.
#if defined(RPC_V86) && !defined(RPC_SMALL_POOL88)
#define RPC_POOL88 1
enum { RPC_PROBE_BYTES=8192*1024 };
#else
enum { RPC_PROBE_BYTES=4096*1024 };
#endif
struct rpc_probe_state {
    unsigned active, exit[3][8];
    unsigned remaining[3], chain_sum, dispatch_short, dispatch_sum, rearm_start;
    unsigned partial_start, partial_steps_start;
    unsigned restore_start, kept_start, read_fill, read_io, read_conflict;
    unsigned read_second, read_replace;
    unsigned loads_start, ldm_start, deferred_start, control_start, conditional_start;
};
extern struct rpc_probe_state rpc_probe;
extern uintptr_t rpc_probe_base;
extern uint16_t rpc_probe_grants[RPC_PROBE_BYTES/64];

// Add sampling ranges without touching the imported RPCEmu sources.
// Inlined code remains in its caller's bucket. 'used' keeps an anchor
// for each linker range, even if an LTO test runs no guest instructions.
#define RPC_SAMPLE_RANGE(fn,key) \
    extern __typeof__(fn) fn __attribute__((used,section(#key)))
RPC_SAMPLE_RANGE(arm_exec,rpc_scalar_pc);
extern int rpc_midi_gate88(uint32_t op);
static inline int rpc_midi_direct88(uint32_t op)
{
    return __builtin_expect((op&0x00fdffffu)==0x000404cau,0) && rpc_midi_gate88(op);
}
extern void rpc_swi_prepare(uint32_t op);
RPC_SAMPLE_RANGE(rpc_swi_prepare,rpc_trap_pc);
RPC_SAMPLE_RANGE(opSWI,rpc_trap_pc);
RPC_SAMPLE_RANGE(exception,rpc_trap_pc);
RPC_SAMPLE_RANGE(updatemode_at,rpc_trap_pc);
RPC_SAMPLE_RANGE(getpccache,rpc_memory_pc);
RPC_SAMPLE_RANGE(readmemfl,rpc_memory_pc);
RPC_SAMPLE_RANGE(readmemfb,rpc_memory_pc);
RPC_SAMPLE_RANGE(writememfl,rpc_memory_pc);
RPC_SAMPLE_RANGE(writememfb,rpc_memory_pc);
#undef RPC_SAMPLE_RANGE

// Exact MSR (register or rotated immediate), or a P-form compare.
// Never admit a register encoding that aliases a multiply or ARMv4
// halfword operation. Predicate evaluation remains at the call site.
static inline int rpc_psr_tail(uint32_t op)
{
    if ((op&0x0c00f000)!=0x0000f000) return 0;
    if ((op&0x01900000)==0x01100000)
        return (op&(1u<<25)) || (op&0x90)!=0x90;
    return (op&0x0fb0f000)==0x0320f000 ||
           ((op&0x0fb0fff0)==0x0120f000 && (op&15)!=15);
}

struct rpc_tail84 {
    unsigned fit,continued,words;
};
struct rpc_batch {
    unsigned long long completed;
    unsigned trace, boundary;
    unsigned reference, accelerated; // rolling count for the 2 s live interval
    unsigned old_burst, no_native, translated, blocks;
    unsigned evictions, modified, guards, links, chains;
    unsigned deferred, tails, cold, fetch_misses, empty_guards;
    unsigned handoffs, direct_calls, direct_returns, direct_psr;
    // Contiguous stores share one base register on the HPS.
    unsigned done, fetch_pc, fetch_op;
    unsigned watches, unwatch, masked, rearmed;
    unsigned partial, partial_steps;
    unsigned direct_loads, direct_ldm, direct_deferred, direct_control, conditional_swi;
    unsigned quiet; // live runs crossing the midpoint without device work
    unsigned boot_poll; // proven one-shot IOMD latch/read pair, boot only
    unsigned restore_guards; // live MOVS/LDM^ sent to direct handlers after a guard
    unsigned watch_kept; // disjoint stores that kept the page's code watched
    unsigned watch_busy; // disjoint writes retiring a busy mixed-use page
    unsigned fast_vram, fast_alias, native_vram, native_stm;
    struct rpc_tail84 tail84;
    unsigned compact86,extra86;
    unsigned sample86,first86; // sampled C starts of validated native chains
    unsigned carry85,flags85,reuse85,avoid85,pool85,rebuilt85;
    unsigned probes85,hits85,exact85; // entry predictors, completed budgets
    unsigned call84, join84, flags84; // build events, not dynamic hit counts
    unsigned vector83, resume83, status83; // retired without decoder re-entry
};
extern struct rpc_batch rpc_batch;
#ifndef RPC_BASE79
#define RPC_STM80 1
extern unsigned rpc_stm_page80(uint32_t list,uint32_t va,uint32_t pc,uint32_t *page);
#endif
extern unsigned rpc_pixel_write(uint32_t *page,uint32_t va,uint32_t value,uint32_t site);
extern unsigned rpc_boot_repeat(unsigned cycle,const uint32_t *page);
// Only the guest CPU writes live main RAM. One reverse link per native
// slot, outside the hot dispatch table. A watched backing page cannot
// have any direct write grant, even through a different VA.
struct rpc_watch {
    struct rpc_watch **prev;
    union {
        struct rpc_watch *next;      // linked
        const uint32_t *revoked;     // detached by a store
    };
    const uint32_t **trusted;
    unsigned retry;
    // One bit per 32-byte region. covered includes every later node.
    // Unlinking an interior node can leave extra bits, never missing ones.
    uint32_t regions, covered, burst;
};
static inline uint32_t rpc_watch_bit(uint32_t addr)
{
    return 1u<<((addr>>5)&31);
}
static inline void rpc_watch_regions(struct rpc_watch *w, uint32_t regions)
{
    // Narrow a newly linked node only. Until publication its initial
    // all-ones mask safely covers a trace under construction.
    w->regions=regions ? regions : UINT32_MAX;
    w->covered=w->regions | (w->next ? w->next->covered : 0);
}
static inline void rpc_unlink(struct rpc_watch *w)
{
    w->retry=0;
    if (!w->prev) return;
    *w->prev=w->next;
    if (w->next) w->next->prev=w->prev;
    w->prev=NULL;
}
extern void rpc_watch_code(struct rpc_watch *,const uint32_t *,const uint32_t **);
#ifdef RPC_V83
extern int rpc_video_backing83(const uint32_t *);
#ifdef RPC_WATCH83
extern int rpc_arm_video83(struct rpc_watch *,const uint32_t **,const uint32_t *,
                           const uint32_t *,unsigned,unsigned);
#endif
#endif
// Only a freshly compiled linear block gets one retry. A second store
// after rearming leaves it on snapshots until the next compilation.
enum { RPC_REARM_HITS=32 };
static inline void rpc_watch_linear(struct rpc_watch *w,const uint32_t *base,
                                    const uint32_t **trusted)
{
    rpc_watch_code(w,base,trusted);
    w->retry=*trusted ? RPC_REARM_HITS : 0;
}
// Called only after comparing every opcode with a linear snapshot.
// Never transfer eligibility to a remapped page, even for identical code.
static inline void rpc_confirm_linear(struct rpc_watch *w,const uint32_t *base,
                                      const uint32_t **trusted)
{
    if (!w->retry || w->prev) return;
    if (w->revoked!=base) { w->retry=0; return; }
    if (--w->retry) return;
    uint32_t regions=w->regions;
    rpc_watch_code(w,base,trusted);
    if (*trusted) {
        rpc_watch_regions(w,regions);
        ++rpc_batch.rearmed;
    }
}
// One bounded opportunity for very hot chain-only targets to regain
// their physical code watch after startup. They may never enter the
// ordinary C retry path. A sample is only a hint, never a permission.
// The caller supplies the current backing from a valid RAM fetch grant.
static inline int rpc_rearm_snapshot(struct rpc_watch *w,const uint32_t **trusted,
                                    const uint32_t *base,const uint32_t *copy,
                                    unsigned offset,unsigned n,int enable)
{
    if (*trusted || !base || w->prev ||
        w->trusted!=trusted || w->revoked!=base || !n || n>256 || offset>256-n ||
        memcmp(base+offset,copy,n*sizeof(*copy))) return 0;
    if (!enable) return 1;
    // rpc_watch_code revokes data grants through every alias in both
    // privilege banks before publishing trust. Recompute the region
    // mask from this exact linear extent, never from old slot metadata.
    uint32_t regions=0;
    for (unsigned i=0;i<n;++i) regions |= rpc_watch_bit(4*(offset+i));
    rpc_watch_code(w,base,trusted);
    if (!*trusted) return 0;
    rpc_watch_regions(w,regions);
    w->retry=0; // the next overlap returns to snapshots, with no new retry
    return 1;
}
// Keep playback out of the desktop profiler. The sampled stream recorder
// checks its own live mapping only after an entire A32 chain has returned.
static inline int rpc_retry_snapshot(struct rpc_watch *w,const uint32_t **trusted,
                                    const uint32_t *base,const uint32_t *copy,
                                    unsigned offset,unsigned n,int enable)
{
    return !rpc_stream_active &&
        rpc_rearm_snapshot(w,trusted,base,copy,offset,n,enable);
}
extern int rpc_rewatch_destination(uint32_t pc,const uint32_t *base,int enable);
extern const uint32_t *rpc_rom_base;
extern uint32_t rpc_rom_bytes;
extern int rpc_devices_idle(void);
extern void rpc_boundary(uint32_t pc, uint32_t op, unsigned cycle)
    __attribute__((used,section("rpc_boundary_pc")));

static inline void rpc_instruction(uint32_t pc, uint32_t op, unsigned cycle)
{
    // arm_exec is exactly 200 steps. Tick the 2 MHz boot clock before
    // instructions 101, 201, 301 ... and retain exact stop/exception PCs.
    if (__builtin_expect(cycle >= rpc_batch.boundary, 0))
        rpc_boundary(pc, op, cycle);
    rpc_batch.done = cycle + 1;
    rpc_batch.fetch_pc = pc;
    rpc_batch.fetch_op = op;
}

static inline void rpc_batch_end(void)
{
    rpc_batch.completed += 200;
    rpc_batch.done = rpc_batch.boundary = 0;
}

struct mapping {
    uint32_t tag;
    uint32_t *base;
};
// One table each for fetch, read and write. The folded index only
// selects a candidate. The tag always checks the full VA and privilege.
// The A32 emitter uses the same data hash, mask and row pitch.
enum { RPC_GRANTS = 256 };
#ifndef RPC_NO_WAY66
// Keep the fetch/read/write ABI of the primary table. A second read
// grant is two rows past the first. Both belong to the same privilege.
#define RPC_READ_WAY 3
#endif
// The native ABI uses rows 0..2. Row 4 is an independent write
// permission, never inferred from a read. Only used in stream mode.
#define RPC_WRITE_WAY 4
enum { RPC_ROWS = 5 };
extern struct mapping (*mappings)[RPC_GRANTS];
enum { RPC_TRACKED = 4 }; // writes to VRAM, active page tables or watched code

static inline struct mapping *rpc_entry(uint32_t va, unsigned kind)
{
    // Equal offsets in different 64 KiB regions (e.g. code, stack and
    // workspace) need not evict each other. Tags still check the full VA.
    unsigned folded = (va >> 10) ^ (va >> 16);
    if (!kind) folded ^= va >> 22; // disambiguate distant ROM and RAM code
    return &mappings[kind][folded & (RPC_GRANTS-1)];
}

static inline uint32_t rpc_tag(uint32_t va)
{
    return (va & ~1023u) | 2u | (uint32_t)memmode; // bit 1 = valid
}

// A branch to a cached code page needs only the fetch grant, not
// another call through the memory decoder. Keep the faulting VA exact.
static inline const uint32_t *rpc_fetch_page(uint32_t va)
{
    struct mapping *m = rpc_entry(va, 0);
    if (m->tag == rpc_tag(va)) return m->base;
    return getpccache(va) - ((va >> 2) & 255u);
}

// In the hottest LDR/STR paths avoid a call for scalar RAM transfers.
// Device registers never populate a cache entry. Keep VRAM and translation
// table stores on the original path so writes remain observable.
static inline uint32_t *rpc_scalar(uint32_t va, unsigned kind)
{
    struct mapping *m = rpc_entry(va, kind);
    if (m->tag != rpc_tag(va)) return NULL;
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

extern int rpc_vram_stm(uint32_t opcode, uint32_t addr, uint32_t pc);
extern int rpc_vram_write(uint32_t addr, uint32_t value, unsigned byte, uint32_t pc);
extern void rpc_sample_store(uint32_t pc,uint32_t opcode,unsigned single);

// Evaluate the same subset of addressing modes as the single STR[B]
// emitter. No memory access and no architectural side effects. Keep
// the original base and the data register live until all checks pass.
static inline int rpc_store_operand(uint32_t opcode,uint32_t *va,uint32_t *wb)
{
    unsigned pre=opcode&(1u<<24), update=opcode&(1u<<21);
    if ((opcode&0x0c100000)!=0x04000000 || (opcode>>28)==15 ||
        RN==15 || RD==15 || (!pre && update)) return 0;
    uint32_t base=arm.reg[RN], d=opcode&4095;
    if (opcode&(1u<<25)) {
        if ((opcode&16) || RM==15) return 0;
        uint32_t v=arm.reg[RM];
        unsigned shift=(opcode>>7)&31;
        switch ((opcode>>5)&3) {
            case 0: d=v<<shift; break;
            case 1: d=shift ? v>>shift : 0; break;
            case 2: d=(uint32_t)((int32_t)v>>(shift ? shift:31)); break;
            default:
                d=shift ? (v>>shift)|(v<<(32-shift)) :
                    (v>>1)|((arm.reg[cpsr]&CFLAG)<<2);
        }
    }
    *wb=(opcode&(1u<<23)) ? base+d : base-d;
    *va=pre ? *wb : base;
    return 1;
}

// Only after a single-store side exit, never halfway through a body.
// The dispatcher must validate the successor afresh, even on self-patch.
static inline int rpc_finish_store(uint32_t pc,uint32_t opcode,const struct mapping *fetch)
{
    uint32_t va, wb;
    if (!rpc_store_operand(opcode,&va,&wb)) return 0;
    unsigned byte=opcode&(1u<<22);
    uint32_t value=arm.reg[RD];
    struct mapping *m=rpc_entry(va,2);
    if (m->tag==(rpc_tag(va)|RPC_TRACKED)) {
        if (!rpc_vram_write(byte ? va : va&~3u,value,byte,pc)) return 0;
        ++rpc_batch.fast_vram;
    } else {
        if (m->tag!=rpc_tag(va)) m=rpc_entry(va,RPC_WRITE_WAY);
        if (m->tag!=rpc_tag(va) || m->base!=fetch->base) return 0;
        if (byte) ((uint8_t *)m->base)[va&1023]=(uint8_t)value;
        else m->base[(va>>2)&255]=value;
        ++rpc_batch.fast_alias;
    }
    if (!(opcode&(1u<<24)) || (opcode&(1u<<21))) arm.reg[RN]=wb;
    return 1;
}

// One grant covers a whole LDM/STM within a 1 KiB AP quarter. Keep the
// upstream path for device registers, descriptor writes, unusual VRAM stores,
// cross-quarter accesses and aborts. The register order and writeback order
// below match RPCEmu's arm_common.c for the SA-110.
static inline __attribute__((section("rpc_memory_pc"))) int rpc_multiple(uint32_t opcode, uint32_t address, uint32_t writeback)
{
    uint32_t addr = address & ~3u, mask = opcode & 0x7fff;
    int load = !!(opcode & (1u << 20));
    int psr = !!(opcode & (1u << 22));
    int pc = !!(opcode & (1u << 15));
    int wb = (opcode & (1u << 21)) && RN != 15;
    if (!mask || (arm.event & 0x40) ||
        (addr & 1023) + arm_ldm_stm_offset(opcode) > 1024) return 0;
    uint32_t *p = rpc_scalar(addr, load ? 1 : 2);
    if (!p) {
        if (load || psr || pc || !arm.stm_writeback_at_end ||
            !rpc_vram_stm(opcode,addr,PC)) return 0;
        if (wb) arm.reg[RN] = writeback;
        return 1;
    }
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
