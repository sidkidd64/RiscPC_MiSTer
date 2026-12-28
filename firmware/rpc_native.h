// SPDX-License-Identifier: GPL-2.0-only
// A32 backend for the MiSTer Cortex-A9. Stateless translations of hot,
// straight-line ARMv4 sequences. The interpreter retains interrupts, timing,
// exceptions, CP15, peripherals and the complete SA-110 instruction set.
//
// j_chain passes r0 = guest reg[], r1 = current executable 1 KiB
// backing page, r2 = read/write grant tables, r3 = validated fetch tag
// (VA page plus permission in bits 9..0). r4 = guest R15, r5 = guest CPSR.
// All bodies preserve r0-r3, r10 (active block), lr and the upper 24 bits of r11.
// All guest register numbers select bounded offsets, never host registers.
// No guest addresses or words are ever used as host branch targets.
#if defined(__arm__) && !defined(RPC_DISABLE_NATIVE)
#include <sys/mman.h>
#include <unistd.h>
#include <stddef.h>
extern int rpc_edges77(void);

// Hot tags are separate from the opcode snapshots. A whole four-way
// set fits in 64 bytes on ARM. Successors are replaceable hints only.
// The temporary emitter must also fit a load/store-heavy stereo loop
// including its back edge. Published bodies still pay only for used cells.
enum { J_SETS=4096, J_WAYS=4, J_SLOTS=J_SETS*J_WAYS,
       J_BODY=320, J_MAX=24, J_WORDS=J_BODY+2*J_MAX+128, J_HEAT=8,
       J_TRACE=0x8000, J_UNIT=RPC_PROBE_BYTES/65536, J_PER_PAGE=4096/J_UNIT,
       J_PAGES=RPC_PROBE_BYTES/4096 };
struct j_block {
    uint32_t key;
    const uint32_t *trusted; // exact 1 KiB backing base, NULL for snapshots
    // Signed displacement in j_cache slots. Zero points at this same
    // slot. All writes derive from two slots in this fixed table, so
    // replacement can change the key but never move the hinted slot.
    int16_t link;
    uint16_t cell;
    uint8_t count, fetch;
    // Cold blocks do not participate in linking. Once published the same
    // two bytes hold a second validated successor (e.g. taken/not taken).
    // Low 15 bits are another signed slot delta. Bit 15 marks a
    // non-linear trace that requires continuous trust.
    union { uint16_t other; uint8_t heat; };
};
// Short forms live on the same RX page as their full body. Keep
// metadata off the normal four-way lookup path. Each choice is
// cell_index:16 | guest_length:16. A missing form never fits a slice.
struct j_parts { uint32_t small,large; };
static struct j_table {
    struct j_block hot[J_SLOTS];
    struct j_parts short_form[J_SLOTS];
#ifdef RPC_V81
    uint32_t return81[256]; // slot indexes only, collision-checked by the linker
#endif
#ifdef RPC_DISPATCH85
    // Descriptor indices, never translated addresses or writable code.
    // Zero after reset is the valid (but initially empty) slot zero.
    uint32_t entry85[1024];
#endif
#ifdef RPC_DISPATCH89
    // One slot hint for SWI entry, one for status changes and returns.
    // Both are cleared with the descriptors on every translation reset.
    uint16_t restart89[2];
#endif
} j_table __attribute__((aligned(64)));
#define j_cache j_table.hot
#ifdef RPC_DISPATCH85
_Static_assert(offsetof(struct j_table,entry85)==393216+1024 &&
               sizeof(j_table.entry85)==4096, "A32 entry predictor layout");
static inline unsigned j_bucket85(uint32_t pc)
{
    return ((pc>>2)^(pc>>12))&1023u;
}
#endif
_Static_assert(offsetof(struct j_table,short_form)==262144 &&
               sizeof(struct j_parts)==8 && offsetof(struct j_parts,large)==4,
               "A32 companion layout");
// Untrusted linear blocks compare each word. Non-linear, same-page
// traces use this storage for the PC of each logical retired instruction.
// A revoked trace is never compared as a linear snapshot or re-entered.
static uint32_t j_snapshot[J_SLOTS][J_MAX];
static struct rpc_watch j_watch[J_SLOTS];
static uint8_t j_hand[J_SETS];
// Full and short entries use 128-byte cells (64 for the control). Keep a
// 16-bit index and 4 KiB publication pages. A recycled page revokes all *current*
// owners before reuse. An old ownership record cannot evict a newer copy
// on a different page. No page is writable during guest execution.
static uint32_t *j_pool;
static unsigned j_head;
static struct j_page {
    uint16_t slot[J_PER_PAGE];
    unsigned used;
} j_pages[J_PAGES];
#ifdef RPC_CACHE85
#include "rpc_cache85.h"
// Lower bound on repeated publications of a PC and PSR key.
static uint32_t j_history85[4096];
#endif
#ifdef RPC_HOT80
static void j_clear80(void);
#endif
void rpc_reset_translations(void)
{
#ifdef RPC_HOT80
    j_clear80();
#endif
    // Unlink first. Watch lists refer to other slots in arbitrary order.
    // Losing the slot tags also makes every snapshot and short form
    // unreachable. Reuse the RX pool via the usual W^X publisher.
    for (unsigned i=0;i<J_SLOTS;++i) rpc_unlink(j_watch+i);
    memset(&j_table,0,sizeof j_table);
    memset(j_hand,0,sizeof j_hand);
    memset(j_pages,0,sizeof j_pages);
#ifdef RPC_CACHE85
    memset(j_recent85,0,sizeof j_recent85);
    memset(j_history85,0,sizeof j_history85);
#endif
    j_head=0;
}
_Static_assert(sizeof(struct j_block)==16 && J_SLOTS<=16384, "A32 signed 15-bit link layout");
static inline uint16_t j_secondary(int16_t delta,unsigned trace)
{
    return ((uint16_t)delta & (J_TRACE-1)) | (trace ? J_TRACE : 0);
}
_Static_assert(sizeof(struct mapping)==8 && offsetof(struct mapping,base)==4, "A32 mapping layout");
_Static_assert(sizeof(mappings[0])==2048, "A32 grant table layout");
_Static_assert(J_UNIT % 4==0 && 4096%J_UNIT==0 && J_WORDS*4<=4096 &&
               J_PER_PAGE*J_PAGES<=65536 && RPC_GRANTS<=256, "A32 page layout");

struct j_emit {
    unsigned at, psr, apsr, forwarded;
    unsigned pending, flags, dirty, owner[10];
    unsigned guards, guarded, targets, skips[J_MAX];
#ifndef RPC_BASE78
    unsigned folds79;
#endif
    unsigned control;     // AL MSR CPSR_c, direct handoff on mode change
    unsigned restore;     // taken 26-bit MOVS or LDM^, before any side effects
    unsigned taken_swi;   // predicated SWI whose taken path exits before retirement
    unsigned saved_row;   // r7 retains the checked primary row on a miss
    unsigned read_tag;    // first guard checks r8 against the read tag in r12
    unsigned write_tag;   // normal STR/STM path, r8 holds the expected tag
    unsigned single_store;// a single STR[B] can retire after the side exit
    unsigned stm_store;   // ordinary STM, no PC, user bank or ambiguous writeback
    unsigned single_read; // single LDR[B] tag misses, plus LDRSH at prefix zero
    // Output and patch arrays are written before use. Avoid clearing
    // them on every compile attempt, even for an unsupported first op.
    uint16_t check[(J_WORDS+15)/16];
    uint32_t code[J_WORDS], path[J_MAX];
    struct j_pixel { uint32_t site; unsigned source, resume; } pixels[J_MAX];
    unsigned guard[3*J_MAX], starts[J_MAX];
};
static inline void je(struct j_emit *e, uint32_t op)
{
    e->code[e->at++] = op;
}
static inline void j_patch(struct j_emit *e, unsigned at)
{
    // Bcc: delta in words relative to the pipelined PC. Intra-block only.
    e->code[at] |= (e->at-at-2) & 0x00ffffff;
}
// A linked return has a known prefix in 1..24. Encode n-256 in
// one MVN so the caller can debit the prefix and charge one speculative
// hop in the same subtraction. A failed candidate removes the charge.
// A taken conditional exits directly instead of branching to another
// BX. Forward joins may replace this exact pair before publication.
static inline void j_link_return(struct j_emit *e,unsigned n)
{
    je(e,0xe3e0c000 | (255-n)); // MVN r12,#(255-n)
    je(e,0xe12fff1e);           // BX lr
}

// All bodies are entered by the single BLX in j_chain. A slow exit
// returns directly to its cold continuation in the same ARM function.
// LR is host-only and preserved even across the checked C wrappers.
// The assembler assertion beside BLX checks this offset on every build.
#define J_SLOW_DELTA 68
#define J_READ_DELTA88 96
#define J_STORE_DELTA88 128
#define J_TEXT_(n) #n
#define J_TEXT(n) J_TEXT_(n)
static inline void j_slow_return(struct j_emit *e)
{
    je(e,0xe24ef000 | J_SLOW_DELTA); // SUB pc,lr,#68 (A32)
}
// Group exits for each faulting instruction out of line. A successful
// memory access needs no prefix marker, and r10 stays live over the body.
static inline void j_guard(struct j_emit *e,unsigned cond,unsigned n)
{
    e->guarded|=1u<<n;
    e->guard[e->guards++]=(n<<16)|e->at;
    je(e,(cond<<28)|0x0a000000);
}
static inline void j_li(struct j_emit *e, unsigned rd, uint32_t value)
{
    // MOVW / MOVT
    je(e,0xe3000000 | (rd<<12) | ((value & 0xf000)<<4) | (value & 4095));
    value >>= 16;
    if (value) je(e,0xe3400000 | (rd<<12) | ((value & 0xf000)<<4) | (value & 4095));
}
static inline void j_load(struct j_emit *e, unsigned dest, unsigned src)
{
    if (src==15) je(e,0xe1a00004 | (dest<<12)); // MOV dest,r4
    else je(e,0xe5900000 | (dest<<12) | (src*4));
}
static inline void j_store(struct j_emit *e, unsigned reg, unsigned src)
{
    je(e,0xe5800000 | (src<<12) | (reg*4));
}
// Insert the branch destination in r8 into the address part of R15 only.
// RPCEmu increments R15 again when it retires the guest instruction.
static void j_pc(struct j_emit *e,unsigned retire)
{
    if (e->psr==5) {
        // Keep both non-address bits, even after MRC into R15. The
        // chain's bias relies on them staying fixed. Bit 2 and up still
        // wrap exactly as in the two-stage retirement of LOADREG.
        je(e,0xe7c18014); // BFI r8,r4,#0,#2
        // In 32-bit mode addition of two words commutes with the
        // low-bit merge, including wrap. A simple return can retire
        // immediately. A general ALU result still uses j_commit.
        je(e,retire ? 0xe2884008 : 0xe2884004); // ADD r4,r8,#8 or #4
        return;
    }
    je(e,0xe2888004); // ADD r8,r8,#4
    je(e,0xe1a08128); // LSR r8,r8,#2
    je(e,0xe7d94118); // BFI r4,r8,#2,#24
    if (retire) je(e,0xe2844004); // preserve carry into the 26-bit PSR
}
// MOVS pc,Rm or LDM {...,pc}^ in 26-bit mode. R8 contains the live
// target. The first +4 precedes the mask merge, the last follows it.
// USR keeps its mode and I/F. Privileged returns can stay in this chain
// if the bank is unchanged. With a held IRQ, changing I/F must return to
// RPCEmu before any side effect so the interrupt is taken precisely.
// Only the taken path reaches this code, and that path ends the block.
// A failed predicate skips every change, including the host flags.
static void j_return26(struct j_emit *e,unsigned n)
{
    _Static_assert(offsetof(ARMState,reg)==0 && offsetof(ARMState,event)<4096,
                   "ARM event layout");
    e->restore|=1u<<n;
    je(e,0xe2888004); // ADD r8,r8,#4
    je(e,0xe0289004); // EOR r9,r8,r4
    je(e,0xe21993c3); // ANDS r9,r9,#0x0c000003 (changed I/F and mode)
    je(e,0x13140003); // TSTNE r4,#3
    je(e,0x00288009); // EOREQ r8,r8,r9 (merge old I/F and mode in USR)
    unsigned same=e->at;
    je(e,0x0a000000); // BEQ unchanged or user
    je(e,0xe3190003); // TST r9,#3
    je(e,0xe5909000 | offsetof(ARMState,event));
    je(e,0x03590000); // CMPEQ r9,#0
    j_guard(e,1,n);
    j_patch(e,same);
    je(e,0xe1a04008); // MOV r4,r8
}
// RPCEmu GETADDR(Rn) strips mode and flags from the 26-bit PC.
// A plain Rm operand (including MOV lr,pc) reads the full guest R15.
static void j_base(struct j_emit *e,unsigned rn)
{
    if (rn!=15) j_load(e,6,rn);
    else {
        je(e,0xe3c46003);                 // BIC r6,r4,#3
        if (e->psr==4) je(e,0xe3c6633f); // BIC r6,r6,#0xfc000000
    }
}
static inline void j_restore(struct j_emit *e)
{
    // MRS, BFI, non-S arithmetic and loads/stores leave APSR untouched.
    // Reuse a preceding compare for predicates and carry consumers.
    if (!e->apsr) je(e,0xe128f000 | e->psr);
    e->apsr=1;
}
// Fold before extracting the index. Bits 10..17 of va ^ (va >> 6)
// are exactly rpc_entry's data hash. Launch both grant words early,
// while their independent full VA + privilege comparison is prepared.
static inline void j_data_index(struct j_emit *e,unsigned reg,unsigned dest)
{
    je(e,0xe0209320 | (reg<<16) | reg); // EOR r9,reg,reg,LSR #6
    je(e,0xe7e79559);         // UBFX r9,r9,#10,#8
    je(e,0xe0820189 | (dest<<12));     // ADD dest,r2,r9,LSL #3
}

// VA r6, optional writeback r7. All aborts occur before the first side
// effect. Only exact, current, untracked grants permit direct access.
// Store aliases of this block must exit to the live opcode decoder even
// if they came from a completely different virtual address.
static void j_address(struct j_emit *e,unsigned load,unsigned byte,unsigned span,
                      unsigned n,unsigned writeback)
{
    unsigned begin=e->at, row=9;
    e->apsr=0;                // the grant check clobbers NZCV
#if defined(RPC_READ_WAY) && !defined(RPC_NO_BRIDGE66)
    // Keep the address of the primary grant in r7 when it is free.
    // LDRD can read through either register without a writeback.
    if (load && !writeback && !rpc_stream_active) {
        e->saved_row|=1u<<n;
        row=7;
    }
#endif
    if (!load && rpc_stream_active) {
        e->write_tag|=1u<<n;
        if (!writeback) {
            row=7;
            e->saved_row|=1u<<n;
        }
    }
    j_data_index(e,6,row);
    if (load) {
        e->read_tag|=1u<<n;
        je(e,0xe1c080d0 | (row<<16)); // LDRD r8,r9,[row]
        je(e,0xe1a0c006);     // MOV r12,r6
        je(e,0xe7c9c013);     // BFI r12,r3,#0,#10
    } else {
        je(e,0xe590c800 | (row<<16)); // LDR r12,[row,#2048]
        je(e,0xe1a08006);     // MOV r8,r6
        je(e,0xe5909804 | (row<<16)); // LDR r9,[row,#2052]
        je(e,0xe7c98013);     // BFI r8,r3,#0,#10
    }
    je(e,0xe158000c);         // CMP r8,r12 (equality only)
    j_guard(e,1,n);           // BNE
    if (!load) {
        je(e,0xe1590001);     // CMP r9,r1
        j_guard(e,0,n);
    }
    for (unsigned i=begin;i<e->at;++i) e->check[i>>4]|=1u<<(i&15);
    if (!span) {
        // One byte/word operation: use a register offset directly in
        // LDR/STR. Keep r6 intact for the SA-110 unaligned load rotation.
        je(e,byte ? 0xe7e98056 : 0xe7e78156); // UBFX r8,r6,#0,#10 or #2,#8
        return;
    }
    je(e,0xe7e78156);         // aligned word index, not byte offset
    if (span>4) {
        je(e,0xe3580000 | (256-span/4)); // last starting word that fits
        j_guard(e,8,n);       // BHI
    }
    je(e,0xe089c108);         // ADD r12,r9,r8,LSL #2
}

// A load whose guards have all succeeded can feed the next arithmetic
// run directly. Nothing can fault until j_commit has written the dirty
// values back. No grants or host addresses survive in the guest cache.
static inline void j_loaded(struct j_emit *e,unsigned h,unsigned rd)
{
    e->owner[h]=rd+1;
    e->dirty|=1u<<h;
}
// Positive 12-bit displacement as an A32 rotated immediate, or ~0.
static inline unsigned j_displacement(unsigned mag)
{
    if (mag<256) return mag;
    if (!(mag&3) && mag<1024) return 0xf00 | (mag>>2);
    if (!(mag&15)) return 0xe00 | (mag>>4);
    return ~0u;
}

// Neighbouring LDRs or STRs on one base can share a single grant.
// Group up to three words or bytes, including postincrement streams.
// Retire nothing on a grant miss, a code alias or a 1 KiB crossing.
static unsigned j_mem_group(struct j_emit *e,const uint32_t *src,unsigned n,
                            unsigned offset)
{
    uint32_t opcode=src[0];
    unsigned load=(opcode>>20)&1, byte=(opcode>>22)&1, width=byte?1:4;
    unsigned post=!(opcode&(1u<<24));
    // AL, immediate indexing. No writeback except [Rn],#width.
    if (RN==15 || (opcode&0xfe200000)!=0xe4000000 ||
        (post && (opcode&0x800fff)!=(0x800000|width))) return 0;
    unsigned reg[3], count=0, consecutive=1;
    int disp[3], low=0, high=0;
    while (count<3 && n+count<J_MAX && offset+count<256) {
        if (count && (e->targets&(1u<<(n+count)))) break;
        uint32_t op=src[count];
        if ((op^opcode)&(post ? 0xffff0fff : 0xff7f0000)) break;
        unsigned rd=(op>>12)&15;
        if (rd==15 || (post && rd==RN)) break;
        int d=op&4095;
        if (post) d=count*width;
        else if (!(op&(1u<<23))) d=-d;
        if (!count) low=high=d;
        // Limit extra misses and use one rotation amount for all words.
        if (d<high-32 || d>low+32 || (!byte && ((d-low)&3))) break;
        if (d<low) low=d;
        if (d>high) high=d;
        if (count && d!=disp[count-1]+(int)width) consecutive=0;
        reg[count]=rd;
        disp[count++]=d;
        if (load && rd==RN) break; // next address would use the new base
    }
    if (count<2) return 0;
    j_load(e,6,RN);
    if (low) {
        unsigned mag=low<0 ? -low : low;
        // Common row strides (e.g. 640 bytes) fit a rotated immediate.
        unsigned imm=j_displacement(mag);
        if (imm!=~0u) je(e,(low<0 ? 0xe2466000 : 0xe2866000) | imm);
        else {
            j_li(e,8,mag);
            je(e,low<0 ? 0xe0466008 : 0xe0866008);
        }
    }
    unsigned span=high-low+width;
    j_address(e,load,byte,byte ? 0 : span,n,0);
    if (byte) {
        je(e,0xe288c000 | (span-1)); // last byte in grant
        je(e,0xe35c0b01);            // CMP r12,#1024
        j_guard(e,2,n);              // BHS
        je(e,0xe089c008);            // ADD r12,r9,r8
    }
    if (post) {
        je(e,0xe2868000 | span); // preserve unaligned base for writeback
        j_store(e,RN,8);
    }
    if (!load)
        for (unsigned i=0;i<count;++i) j_load(e,7+i,reg[i]);
    if (consecutive && !byte) {
        // LDMIA/STMIA r12,{r7,r8[,r9]}
        je(e,0xe88c0180 | (load<<20) | ((count==3)<<9));
    } else {
        for (unsigned i=0;i<count;++i)
            je(e,0xe58c0000 | (byte<<22) | (load<<20) |
                 ((7+i)<<12) | (unsigned)(disp[i]-low));
    }
    if (load && !byte) je(e,0xe1a06186); // LSL r6,r6,#3
    for (unsigned i=0;i<count;++i) {
        // Keep only the last occurrence of a repeated destination.
        if (reg[i]==reg[count-1] && i+1<count) continue;
        if (!i && reg[i]==reg[1]) continue;
        unsigned r=7+i;
        if (load) {
            if (!byte) je(e,0xe1a00670 | (r<<12) | r); // ROR r,r,r6
            j_loaded(e,r,reg[i]);
        } else e->owner[r]=reg[i]+1; // source is still clean
    }
    e->pending=count*4;
    return count;
}

static inline int j_signed_half(uint32_t opcode)
{
    // ARMv4 LDRSH Rd,[Rn,+/-Rm], pre-indexed without writeback.
    return (opcode&0x0f700ff0)==0x011000f0;
}

// A straight run of data processing instructions has no exception or
// control exit. Cache four guest operands in r6..r9 and commit outstanding
// results before the next possible exit, branch target or PC observation.
// A destination may also be one of the inputs. A predicated destination
// must hold its old value on the false path. r12 is scratch for PSR merges.
static void j_spill(struct j_emit *e,unsigned host)
{
    if (e->dirty & (1u<<host)) {
        j_store(e,e->owner[host]-1,host);
        e->dirty &= ~(1u<<host);
    }
}
static unsigned j_reg(struct j_emit *e,unsigned guest,unsigned read,unsigned *busy)
{
    unsigned slot=0;
    for (unsigned h=6;h<=9;++h) {
        if (e->owner[h]==guest+1) {
            *busy|=1u<<h;
            return h;
        }
        if (!(*busy&(1u<<h)) && (!slot || !e->owner[h] ||
            (e->owner[slot] && (e->dirty&(1u<<slot)) && !(e->dirty&(1u<<h))))) slot=h;
    }
    // At most Rn, Rm and Rs can be pinned before allocating Rd.
    j_spill(e,slot);
    if (read) j_load(e,slot,guest);
    e->owner[slot]=guest+1;
    *busy|=1u<<slot;
    return slot;
}
static void j_commit(struct j_emit *e,unsigned replace_pc)
{
    if (!e->pending) return;
    for (unsigned h=6;h<=9;++h) j_spill(e,h);
    unsigned source=4;
    if (e->flags) {
        // If the predicate failed, APSR still holds the incoming flags.
        je(e,0xe10fc000);              // MRS r12,APSR
        je(e,0xe7dbc010 | e->psr);     // BFI r12,psr,#0,#28
        if (e->psr==4 && !replace_pc) source=12;
        else je(e,0xe1a0000c | (e->psr<<12));
        e->flags=0;
    }
    // USR26 holds flags in R15. Retire from the merged value directly.
    // In a 32-bit mode R15 and CPSR are independent.
    if (!replace_pc) je(e,0xe2804000 | (source<<16) | e->pending);
    e->forwarded=e->owner[8];
    memset(e->owner,0,sizeof e->owner);
    e->pending=0;
}
// Keep multiply chains in the same four-register cache as the surrounding
// data processing. Long operations have at most four distinct operands.
// A32 on the Cortex-A9 preserves CV for flag-setting multiplies, so restore
// them first, including on an unconditional multiply after a grant check.
static inline int j_multiply(uint32_t opcode)
{
    unsigned kind=opcode & 0x0f8000f0;
    unsigned wide=kind==0x00800090;
    if (!wide && (opcode&0x0fc000f0)!=0x90) return 0;
    if ((opcode>>28)==15 || MULRD==15 || MULRS==15 || MULRM==15 ||
        MULRN==15 || MULRD==MULRM) return 0;
    if (wide) return arm.arch_v4 && MULRD!=MULRN && MULRN!=MULRM;
    return (opcode&(1u<<21)) || !MULRN;
}
static void j_product(struct j_emit *e,uint32_t opcode)
{
    unsigned pred=(opcode>>28)!=14, wide=(opcode>>23)&1;
    unsigned acc=(opcode>>21)&1, flags=(opcode>>20)&1;
    if (pred || flags) j_restore(e);
    if (!e->pending) e->owner[8]=e->forwarded;
    unsigned pinned=0, lo=0;
    unsigned rm=j_reg(e,MULRM,1,&pinned);
    unsigned rs=j_reg(e,MULRS,1,&pinned);
    if (acc || wide) lo=j_reg(e,MULRN,acc || pred,&pinned);
    unsigned hi=j_reg(e,MULRD,(wide && acc) || pred,&pinned);
    je(e,(opcode&0xf0f00000u) | (hi<<16) | (lo<<12) | (rs<<8) | 0x90 | rm);
    e->dirty|=1u<<hi;
    if (wide) e->dirty|=1u<<lo;
    if (flags) e->apsr=e->flags=1;
    e->pending+=4;
}
// Continue through status operations in the current native body. A change
// of address width or bank still belongs to the decoder. Never commit a
// speculative flag/mask update before checking the live bank and IRQ state.
// j_commit has materialised guest inputs, R15, and CPSR before this point.
static int j_status(struct j_emit *e,uint32_t opcode,unsigned n)
{
    _Static_assert(offsetof(ARMState,reg)==0 && offsetof(ARMState,mode)<4096 &&
                   offsetof(ARMState,event)<4096 && offsetof(ARMState,spsr)<4096 &&
                   PSR_BITS_VALID==0xf00000dfu, "SA-110 status layout");
    unsigned cond=opcode>>28, imm=opcode&(1u<<25), compare=opcode&(1u<<20);
    unsigned saved=opcode&(1u<<22), skip=0, user=0;
    if (cond==15 || !rpc_psr_tail(opcode)) return 0;
    // Stream profile uses the v64 direct control transfer boundary.
    if (rpc_stream_active && !compare && !saved && (opcode&0x10000)) return 0;
    // If an unconditional immediate requests a different bank at
    // compile time, prefer the existing direct handler to a repeated
    // guard failure. This is only a translation choice. The handler
    // always uses the current mode, flags and live opcode on entry.
    if (!compare && !saved && imm && cond==14 && (opcode&0x10000) &&
        ARM_MODE_PRIV(arm.mode) && (arm_imm(opcode)&31)!=arm.mode) return 0;
    // Register-counted shifts use the full RPCEmu shifter.
    if (compare && !imm && (opcode&16)) return 0;
    if (cond!=14 || (compare && !imm && (opcode&0xff0)==0x60)) j_restore(e);
    if (cond!=14) {
        skip=e->at;
        je(e,((cond^1)<<28)|0x0a000000);
    }
    e->forwarded=e->apsr=0;
    if (compare && e->psr==4) {
        // TSTP, TEQP, CMPP, CMNP use GETADDR(Rn) but full Rm. On
        // SA-110 the result supplies PSR bits, not arithmetic flags.
        static const uint32_t ops[4]={0xe0068000,0xe0268000,0xe0468000,0xe0868000};
        j_base(e,RN);
        if (!imm) j_load(e,7,RM);
        je(e,ops[(opcode>>21)&3] | (imm ? 0x02000000|(opcode&4095) : (opcode&0xfe0)|7));
        je(e,0xe3140003);       // TST r4,#3
        unsigned privileged=e->at;
        je(e,0x1a000000);       // BNE privileged
        je(e,0xe7db8014);       // BFI r8,r4,#0,#28 (USR keeps IF,PC,mode)
        unsigned join=e->at;
        je(e,0xea000000);
        j_patch(e,privileged);
        je(e,0xe0246008);       // EOR r6,r4,r8
        je(e,0xe3160003);       // TST r6,#3
        j_guard(e,1,n);         // change of bank
        je(e,0xe5907000|offsetof(ARMState,event));
        je(e,0xe3570000);       // pending interrupt: let the scalar path retire
        j_guard(e,1,n);
        je(e,0xe1a07124);       // LSR r7,r4,#2
        je(e,0xe7d98117);       // BFI r8,r7,#2,#24
        j_patch(e,join);
        je(e,0xe1a04008);       // MOV r4,r8
    } else if (compare || saved) {
        // In 32-bit mode a P-form compare copies the live SPSR in
        // privileged modes, including the SYS case in pinned RPCEmu.
        // MSR SPSR is instead ignored in both USER and SYS.
        je(e,0xe5909000 | offsetof(ARMState,mode));
        je(e,0xe219700f);       // ANDS r7,r9,#15
        if (!compare) je(e,0x1357000f); // CMPNE r7,#15
        user=e->at;
        je(e,0x0a000000);       // BEQ no write
        je(e,0xe0807107);       // ADD r7,r0,r7,LSL #2
        je(e,0xe5976000 | offsetof(ARMState,spsr));
        if (compare) {
            je(e,0xe206801f);   // AND r8,r6,#31
            je(e,0xe1580009);   // CMP r8,r9
            j_guard(e,1,n);
            je(e,0xe5907000|offsetof(ARMState,event));
            je(e,0xe3570000);
            j_guard(e,1,n);
            je(e,0xe1a05006);   // MOV r5,r6
        } else {
            unsigned mask=msrlookup[RN]&PSR_BITS_VALID;
            if (imm) je(e,0xe3a08000|(opcode&4095));
            else j_load(e,8,RM);
            j_li(e,9,mask);
            je(e,0xe1c66009);   // BIC r6,r6,r9
            je(e,0xe0088009);   // AND r8,r8,r9
            je(e,0xe1866008);   // ORR r6,r6,r8
            je(e,0xe5876000 | offsetof(ARMState,spsr));
        }
        j_patch(e,user);
    } else {
        // Even a flags-only write may request a bank change through a
        // stale 26-bit shadow. Derive the new control byte before any
        // architectural writes, using the old one in unprivileged mode.
        unsigned control=opcode&0x10000;
        je(e,0xe5909000|offsetof(ARMState,mode));
        if (control || (opcode&0x80000)) {
            if (imm) je(e,0xe3a08000|(opcode&4095));
            else j_load(e,8,RM);
        }
        if (control) {
            je(e,0xe5906000|offsetof(ARMState,event));
            je(e,0xe319000f);   // TST r9,#15
            je(e,0x01a07005);   // MOVEQ r7,r5 (USER)
            je(e,0x11a07008);   // MOVNE r7,r8
            je(e,0xe207c01f);   // AND r12,r7,#31
            je(e,0xe15c0009);   // CMP r12,r9
            je(e,0x03560000);   // CMPEQ r6,#0 (no pending event)
            j_guard(e,1,n);
            if (cond==14) e->control|=1u<<n;
            // Write the control field in the CPSR shadow while keeping
            // the host-independent SA-110 mask, including its reserved T.
            je(e,0xe3c550df);   // BIC r5,r5,#0xdf
            je(e,0xe20770df);   // AND r7,r7,#0xdf
            je(e,0xe1855007);   // ORR r5,r5,r7
            if (e->psr==4) {
                // USER26 keeps the live IF pair even if the shadow is
                // stale. The bank check also protects our chain bias.
                je(e,0xe319000f); // TST r9,#15
                je(e,0x11a06328); // MOVNE r6,r8,LSR #6
                je(e,0x17db4d16); // BFINE r4,r6,#26,#2
            }
        } else {
            je(e,0xe205601f);   // AND r6,r5,#31
            je(e,0xe1560009);   // CMP r6,r9
            j_guard(e,1,n);
        }
        if (opcode&0x80000) {
            je(e,0xe7db8015);   // BFI r8,r5,#0,#28
            je(e,0xe1a05008);   // MOV r5,r8
            if (e->psr==4) {
                je(e,0xe7db8014);
                je(e,0xe1a04008);
            }
        }
    }
    if (cond!=14) j_patch(e,skip);
    je(e,0xe2844004);
    return 1;
}

static int j_alu(struct j_emit *e,uint32_t opcode,unsigned n)
{
    // Canonical MRS Rd,CPSR. Rn=15 forced j_commit before entry,
    // so both the NZCV result and any 26-bit PC carry are already live.
    // Predicate the shadow update too.
    if ((opcode&0x0fff0fff)==0x010f0000 && RD!=15 && (opcode>>28)!=15) {
        unsigned pred=(opcode>>28)!=14, cc=opcode&0xf0000000, busy=0;
        if (pred) j_restore(e);
        e->owner[8]=e->forwarded;
        unsigned rd=j_reg(e,RD,pred,&busy);
        if (e->psr==4) {
            je(e,cc|0x0204523f); // AND r5,r4,#0xf0000003
            je(e,cc|0x0204c303); // AND r12,r4,#0x0c000000
            je(e,cc|0x01855a2c); // ORR r5,r5,r12,LSR #20
        }
        je(e,cc|0x01a00005|(rd<<12)); // MOV rd,r5
        e->dirty|=1u<<rd;
        e->pending=4;
        return 0;
    }
    // MRS Rd,SPSR reads the live bank. USR and SYS lack an SPSR and
    // return CPSR without writing the 26-bit shadow. No bank pointer or
    // mode is baked into the translation. Preserve Rd on a false predicate.
    if ((opcode&0x0fff0fff)==0x014f0000 && RD!=15 && (opcode>>28)!=15) {
        _Static_assert(offsetof(ARMState,reg)==0 && offsetof(ARMState,spsr)<4096,
                       "ARM register bank layout");
        unsigned cond=opcode>>28, busy=0, skip=0;
        e->owner[8]=e->forwarded;
        unsigned rd=j_reg(e,RD,cond!=14,&busy);
        if (cond!=14) {
            j_restore(e);
            skip=e->at;
            je(e,((cond^1)<<28)|0x0a000000);
        }
        if (e->psr==4) {
            je(e,0xe214c003);             // ANDS r12,r4,#3
        } else {
            je(e,0xe590c000 | offsetof(ARMState,mode));
            je(e,0xe21cc00f);             // ANDS r12,r12,#15
            je(e,0x135c000f);             // CMPNE r12,#15 (SYS)
        }
        je(e,0x1080c10c);                 // ADDNE r12,r0,r12,LSL #2
        je(e,0x159c0000 | (rd<<12) | offsetof(ARMState,spsr));
        if (e->psr==4) {
            je(e,0x0204020f | (rd<<12)); // ANDEQ rd,r4,#0xf0000000
            je(e,0x0204c303);             // ANDEQ r12,r4,#0x0c000000
            je(e,0x01800a2c | (rd<<16) | (rd<<12)); // ORREQ rd,rd,r12,LSR #20
        } else je(e,0x01a00005 | (rd<<12));
        if (cond!=14) j_patch(e,skip);
        e->apsr=0;
        e->dirty|=1u<<rd;
        e->pending=4;
        return 0;
    }
    // The usual subroutine return does not need a register allocation
    // followed by a MOV to r8. Keep both +4 steps, including the precise
    // order of 26-bit wrapping relative to PSR insertion.
    if (((opcode&0x0ffffff0)==0x01a0f000 ||
         (e->psr==4 && (opcode&0x0ffffff0)==0x01b0f000)) &&
        RM!=15 && (opcode>>28)!=15) {
        unsigned cond=opcode>>28, skip=0;
        if (cond!=14) {
            j_restore(e);
            skip=e->at;
            je(e,((cond^1)<<28)|0x0a000000);
        }
        if (e->forwarded!=RM+1) j_load(e,8,RM);
        if (opcode&(1u<<20)) {
            j_return26(e,n);
            je(e,0xe2844004);
        } else j_pc(e,1);
        if (cond!=14) {
            // Return on the taken path. A failed predicate leaves r8
            // and APSR untouched, so the fall-through can stay native.
            j_link_return(e,n+1);
            j_patch(e,skip);
            je(e,0xe2844004);
        }
        return cond==14;
    }
    unsigned group=(opcode>>25)&7, op=(opcode>>21)&15;
    unsigned s=(opcode>>20)&1, cond=opcode>>28, test=op>=8 && op<=11;
    unsigned unary=op==13 || op==15;
    unsigned regshift=!group && (opcode&16), rs=(opcode>>8)&15;
    unsigned rrx=!group && (opcode&0xff0)==0x60;
    unsigned logical=op<2 || op==8 || op==9 || op>=12;
    if (cond==15 || (test && !s) || (s && RD==15) ||
        (regshift && ((opcode&128) || rs==15 || RM==15 || RD==15 || RN==15))) return -1;
    if (cond!=14 || rrx || (s && logical) || (op>=5 && op<=7)) j_restore(e);
    if (!e->pending) e->owner[8]=e->forwarded;
    unsigned busy=0, rn=0, operand, rd=0;
    if (!unary) {
        if (RN==15) { // GETADDR(Rn) strips mode and flags, unlike Rm
            je(e,0xe3c4c003);
            if (e->psr==4) je(e,0xe3ccc33f);
            rn=12;
        } else rn=j_reg(e,RN,1,&busy);
    }
    if (group) operand=0x02000000 | (opcode&4095);
    else {
        operand=RM==15 ? 4 : j_reg(e,RM,1,&busy);
        operand|=regshift ? (opcode&0x70)|(j_reg(e,rs,1,&busy)<<8) : (opcode&0xfe0);
    }
    if (!test) {
        if (RD==15) rd=8; // final instruction, clean inputs only
        else {
            rd=j_reg(e,RD,cond!=14,&busy);
            e->dirty|=1u<<rd;
        }
    }
    je(e,(cond<<28) | (op<<21) | (s<<20) | (rn<<16) | (rd<<12) | operand);
    if (s) e->apsr=e->flags=1;
    e->pending+=4;
    if (RD!=15) return 0;
    unsigned skip=e->at;
    if (cond!=14) je(e,((cond^1)<<28)|0x0a000000);
    j_pc(e,0);
    if (cond!=14) j_patch(e,skip);
    return 1;
}

// LDR[B] Rd,[Rn,#imm] / data operation on Rd / STR[B] Rd,[Rn,#imm].
// Read and write grants have the same index, but independently require
// the exact current tag. Compare their backing, reject code aliases and
// leave before the load on any miss. There are no joins, PC operands,
// privilege changes or observable memory accesses inside this triplet.
static unsigned j_update(struct j_emit *e,const uint32_t *src,unsigned n,
                         unsigned offset)
{
    uint32_t first=src[0];
    unsigned rd=(first>>12)&15, base=(first>>16)&15;
    if ((first&0xff300000)!=0xe5100000 || base==15 || rd==15 || rd==base ||
        offset>=252 || n+2>=J_MAX || (e->targets&(6u<<n)) ||
        src[2]!=(first^(1u<<20))) return 0;
    uint32_t opcode=src[1];
    unsigned imm=j_displacement(first&4095), op=(opcode>>21)&15;
    // A regular AL data operation, no special encodings, PC or register
    // shifts. j_alu keeps Rd in r8 and leaves our checked r12 untouched.
    if (imm==~0u || (opcode&0xfc000000)!=0xe0000000 ||
        RD!=rd || RN==15 || (op>=8 && op<=11) ||
        (!(opcode&(1u<<25)) && ((opcode&16) || RM==15))) return 0;
    j_load(e,6,base);
    if (imm) je(e,((first&(1u<<23)) ? 0xe2866000 : 0xe2466000) | imm);
    unsigned begin=e->at;
    j_data_index(e,6,9);
    je(e,0xe599c000);          // LDR r12,[r9]       read tag
    je(e,0xe5997800);          // LDR r7,[r9,#2048]  write tag
    je(e,0xe1a08006);          // MOV r8,r6
    je(e,0xe7c98013);          // BFI r8,r3,#0,#10
    je(e,0xe158000c);          // CMP r8,r12
    je(e,0x01580007);          // CMPEQ r8,r7
    j_guard(e,1,n);
    je(e,0xe5997004);          // LDR r7,[r9,#4]     read backing
    je(e,0xe5999804);          // LDR r9,[r9,#2052]  write backing
    je(e,0xe1570009);          // CMP r7,r9
    j_guard(e,1,n);
    je(e,0xe1590001);          // CMP r9,r1
    j_guard(e,0,n);
    for (unsigned i=begin;i<e->at;++i) e->check[i>>4]|=1u<<(i&15);
    e->apsr=0;
    unsigned byte=first&(1u<<22);
    je(e,byte ? 0xe7e98056 : 0xe7e78156);
    je(e,byte ? 0xe089c008 : 0xe089c108);
    je(e,0xe59c8000 | byte);   // LDR[B] r8,[r12]
    if (!byte) {
        je(e,0xe1a06186);      // LSL r6,r6,#3
        je(e,0xe1a08678);      // ROR r8,r8,r6
    }
    j_loaded(e,8,rd);
    e->pending=4;
    j_alu(e,opcode,n+1);
    je(e,0xe58c8000 | byte);   // STR[B] r8,[r12]
    e->pending+=4;
    return 3;
}

// Merge post-indexed stereo stores separated only by ALU/MAC operations.
// The base is unavailable to the intervening instructions, so its final
// writeback can retire early once both stores have passed a single guard.
// Only straight-line, PC-free forms are admitted. They use r6..r9 for
// operands, leaving the checked pointer in r12 intact until j_commit.
static unsigned j_stream(struct j_emit *e,const uint32_t *src,unsigned n,
                         unsigned offset)
{
    uint32_t first=src[0];
    unsigned base=(first>>16)&15, left=(first>>12)&15;
    if ((first&0xfff00fff)!=0xe4800004 || base==15 || left==15 || base==left)
        return 0;
    for (unsigned i=1;i<=3 && n+i<J_MAX && offset+i<254;i++) {
        if (e->targets&(1u<<(n+i))) return 0;
        uint32_t opcode=src[i];
        if ((opcode&0xffff0fff)==(first&0xffff0fff)) {
            unsigned right=RD;
            if (i<2 || right==15 || right==base) return 0;
            j_load(e,6,base);
            j_address(e,0,0,8,n,0);
            j_load(e,7,left);
            je(e,0xe58c7000); // STR r7,[r12]
            je(e,0xe2866008);
            j_store(e,base,6);
            e->forwarded=0;
            for (unsigned p=1;p<i;p++) {
                if (j_multiply(src[p])) j_product(e,src[p]);
                else j_alu(e,src[p],n+p);
            }
            unsigned busy=0, value=j_reg(e,right,1,&busy);
            je(e,0xe58c0004 | (value<<12));
            e->pending+=8;
            j_commit(e,0);
            return i+1;
        }
        // No register shifts, PSR operations, control flow, status in PC,
        // table updates, memory accesses or implicit PC inputs.
        if (opcode>>28!=14 || RN==base || RD==base || RN==15 || RD==15) return 0;
        if (j_multiply(opcode)) {
            if (MULRM==base || MULRS==base) return 0;
        } else {
            unsigned group=(opcode>>25)&7;
            if (group>1 || (!group && ((opcode&16) || RM==base || RM==15)) ||
                (opcode&0x01900000)==0x01000000) return 0;
        }
    }
    return 0;
}

// Return -1 to leave the instruction to the interpreter, 0 to continue,
// 1 to end a basic block. The encoder emits only fixed instruction forms.
static int j_one(struct j_emit *e,uint32_t opcode,unsigned n,uint32_t pc,unsigned advance)
{
    unsigned group=(opcode>>25)&7, cond=opcode>>28, s=(opcode>>20)&1;
    unsigned pre=(opcode>>24)&1, up=(opcode>>23)&1, byte=(opcode>>22)&1;
    unsigned update=(opcode>>21)&1;
    if (cond==15) return -1;
    // Reuse a committed value in r8, never across a join or possible exit.
    unsigned prior=e->forwarded-1;
    e->forwarded=0;
    if (cond!=14) j_restore(e);
    unsigned skip=e->at;
    if (cond!=14) je(e,((cond^1)<<28)|0x0a000000);
    int end=0;
    if (j_signed_half(opcode)) {
        if (RN==15 || RM==15 || RD==15) return -1;
        if (prior!=RN) j_load(e,6,RN);
        if (prior!=RM) j_load(e,7,RM);
        je(e,(up ? 0xe0806000:0xe0406000) |
             ((prior==RN ? 8:6)<<16) | (prior==RM ? 8:7));
        // arm_ldrsh reads a word and selects the half by address bit 1.
        // Dropping bit 0 matches odd guest addresses too, and ensures
        // that the halfword never crosses the 1 KiB grant boundary.
        je(e,0xe3c66001); // BIC r6,r6,#1
        j_address(e,1,1,0,n,0);
        if (!n) e->single_read|=1u; // bit zero never selects the direct scalar handoff
        je(e,0xe19980f8); // LDRSH r8,[r9,r8]
        if (cond==14) { j_loaded(e,8,RD); e->pending=4; return 0; }
        j_store(e,RD,8);
    } else if (group==2 && RN==15 && pre && !update && s && (!byte || RD!=15)) {
        // A PC-relative literal in this exact 1 KiB AP quarter can use
        // r1. physical() applies identical permissions to fetch and read,
        // and mapped_word() gives both the same live backing. No native
        // instruction changes the translation or privilege. Across a
        // quarter boundary the independent read grant is still required.
        uint32_t va=(pc+8)&(e->psr==4 ? 0x03fffffcu : 0xfffffffcu);
        va+=up ? opcode&4095u : 0u-(opcode&4095u);
        unsigned base=1;
        if ((pc^va)>=1024) {
            unsigned begin=e->at;
            unsigned off=(rpc_entry(va,1)-mappings[1])*sizeof(struct mapping);
            e->read_tag|=1u<<n;
            je(e,0xe5928000 | off);     // LDR r8,[r2,#tag]
            je(e,0xe5929004 | off);     // LDR r9,[r2,#base]
            j_li(e,12,va&~1023u);
            je(e,0xe7c9c013);          // BFI r12,r3,#0,#10 (permissions only)
            je(e,0xe158000c);          // CMP r8,r12
            e->apsr=0;
            j_guard(e,1,n);
            e->single_read|=1u<<n;
            for (unsigned i=begin;i<e->at;++i) e->check[i>>4]|=1u<<(i&15);
            base=9;
        }
        if (byte) je(e,0xe5d08000 | (base<<16) | (va&1023));
        else {
            je(e,0xe5908000 | (base<<16) | (va&1020));
            if (va&3) je(e,0xe1a08068 | ((va&3)<<10)); // ROR r8,r8,#8/16/24
        }
        if (RD==15) { j_pc(e,1); end=1; }
        else if (cond==14) { j_loaded(e,8,RD); e->pending=4; return 0; }
        else j_store(e,RD,8);
    } else if (group==2 || group==3) {
        unsigned wb=!pre || update;
        if ((RN==15 && wb) || (RD==15 && (!s || byte)) ||
            (!pre && update) || (s && RD==RN && wb)) return -1;
        if (group==3 && ((opcode&16) || RM==15)) return -1;
        if (prior==RN) je(e,0xe1a06008); // MOV r6,r8
        else j_base(e,RN);
        // Pre-indexed, no writeback: compute the address directly in r6.
        unsigned dest=wb ? 7 : 6;
        unsigned imm=j_displacement(opcode&4095);
        if (group==2 && imm!=~0u) {
            if (wb || imm)
                je(e,(up ? 0xe2860000:0xe2460000) | (dest<<12) | imm);
        } else {
            if (group==2) j_li(e,8,opcode & 4095);
            else {
                if (cond==14 && (opcode&0xff0)==0x60) // RRX
                    j_restore(e);
                if (prior!=RM) j_load(e,8,RM);
            }
            je(e,(up ? 0xe0860008:0xe0460008) | (dest<<12) |
                 (group==3 ? (opcode&0xfe0):0));
        }
        if (pre && wb) je(e,0xe1a06007);
        j_address(e,s,byte,0,n,wb);
        if (s) {
            e->single_read|=1u<<n;
            je(e,byte ? 0xe7d98008 : 0xe7998108); // LDR[B] r8,[r9,r8{,LSL #2}]
            if (!byte && !(RN==15 && group==2 && !(opcode&3))) {
                je(e,0xe1a06186); // LSL r6,r6,#3
                je(e,0xe1a08678); // ROR r8,r8,r6
            }
            if (RD==15) { j_pc(e,1); end=1; }
            else if (cond==14) {
                j_loaded(e,8,RD);
                if (wb) j_loaded(e,7,RN);
                e->pending=4;
                return 0;
            } else j_store(e,RD,8);
        } else {
            j_load(e,12,RD);
            je(e,byte ? 0xe7c9c008 : 0xe789c108); // STR[B] r12,[r9,r8{,LSL #2}]
            if ((rpc_stream_active || rpc_fast88) && RN!=15) {
                e->single_store|=1u<<n;
                e->pixels[n]=(struct j_pixel){pc|byte,RD,e->at};
            }
            if (cond==14) {
                if (wb) j_loaded(e,7,RN);
                e->pending=4;
                return 0;
            }
        }
        if (wb) j_store(e,RN,7);
    } else if (group==4) {
        unsigned list=opcode&65535, span=4*__builtin_popcount(list);
        // Bit 22 selects user registers unless loading PC, in which
        // case it restores the PSR. The latter is native only in 26-bit
        // mode. Keep empty lists and ambiguous writeback in RPCEmu.
        unsigned restore=byte && s && (list&0x8000);
        unsigned user=byte && !restore;
        if (!list || RN==15 || (restore && e->psr!=4) ||
            (update && (list&(1u<<RN)))) return -1;
        j_load(e,6,RN);
        // DB begins exactly at the writeback address. r6 survives
        // j_address and the multi-register transfers unchanged.
        unsigned keep=update && (up || !pre || user);
        if (keep) je(e,(up ? 0xe2867000 : 0xe2467000) | span);
        if (!up) je(e,keep ? 0xe1a06007 : 0xe2466000 | span);
        if (pre==up) je(e,0xe2866004);
        j_address(e,s,0,span,n,keep);
        if (user) {
            // No host bank alias survives a block boundary. R0..R7
            // are always shared. Read usrregs[8..14] at execution time,
            // including the FIQ bank. The checked span in r12 cannot
            // fault and r7 retains any required writeback. A store of
            // R15 on the SA-110 uses the full pipelined PC in r4.
            _Static_assert(sizeof(*usrregs)==4,"A32 user register pointers");
            if (list&0x7f00) j_li(e,8,(uintptr_t)usrregs);
            // The pinned CPU's bank mapping guarantees two contiguous
            // sets, R8..R12 and R13..R14, even in FIQ. Load the live
            // bank pointer once per set and address sparse lists by the
            // register number, independently of the memory position.
            unsigned pos=0, bank=0;
            while (list) {
                unsigned reg=__builtin_ctz(list);
                list&=list-1;
                if (reg==15) {
                    je(e,0xe58c4000|pos);       // STR r4,[r12,#pos]
                } else {
                    if (reg>=8 && (!bank || (reg>=13 && bank<13))) {
                        bank=reg;
                        je(e,0xe5989000 | bank*4); // LDR r9,[r8,#bank*4]
                    }
                    if (s) {
                        je(e,0xe59c6000|pos);
                        if (reg<8) j_store(e,reg,6);
                        else je(e,0xe5896000 | (reg-bank)*4);
                    } else {
                        if (reg<8) j_load(e,6,reg);
                        else je(e,0xe5996000 | (reg-bank)*4);
                        je(e,0xe58c6000|pos);
                    }
                }
                pos+=4;
            }
        } else if (restore) {
            // Bit 22 here means restore PSR. Read the final word first,
            // after granting the complete non-MMIO span. Validate it
            // before writeback or any register load. R12 remains the
            // first checked word, and no later instruction can fault.
            je(e,0xe59c8000 | (span-4)); // LDR r8,[r12,#last]
            j_return26(e,n);
            je(e,0xe2844004);
            list&=0x7fff;
            end=1;
            if (cond!=14) e->apsr=1; // skipped path retains j_restore
        }
        // The entire span is word-aligned, granted and in one AP
        // quarter. Move register pairs with one multiword transfer.
        // Keep r7 for writeback and handle the PC separately.
        while (__builtin_popcount(list&0x7fff)>=2) {
            unsigned a=__builtin_ctz(list);
            list &= list-1;
            unsigned b=__builtin_ctz(list);
            list &= list-1;
            // Only pair adjacent aligned slots in the host register
            // file. The guest transfer still uses the checked span.
            if (b==a+1 && !((uintptr_t)&arm.reg[a]&7)) {
                unsigned imm=((a&12)<<6) | ((a&3)<<2);
                if (s) {
                    je(e,0xe8bc0300);
                    je(e,0xe1c080f0 | imm); // STRD r8,r9,[r0,#a*4]
                } else {
                    je(e,0xe1c080d0 | imm); // LDRD r8,r9,[r0,#a*4]
                    je(e,0xe8ac0300);
                }
                continue;
            }
            if (s) {
                je(e,0xe8bc0300); // LDMIA r12!,{r8,r9}
                j_store(e,a,8);
                j_store(e,b,9);
            } else {
                j_load(e,8,a);
                j_load(e,9,b);
                je(e,0xe8ac0300); // STMIA r12!,{r8,r9}
            }
        }
        // The last two POP words can share a host load even when the
        // final register is PC. Once the span has passed all guards, r6
        // is free unless it still carries a decrement-before writeback.
        if (s && (list&0x8000) && (list&0x7fff) && (!update || keep)) {
            je(e,0xe89c0140); // LDMIA r12,{r6,r8}
            j_store(e,__builtin_ctz(list),6);
            j_pc(e,1);
            end=1;
            list=0;
        }
        unsigned off=0;
        while (list) {
            unsigned reg=__builtin_ctz(list);
            list &= list-1;
            if (s) {
                je(e,0xe59c8000 | off);
                if (reg==15) {
                    j_pc(e,1);
                    end=1;
                }
                else j_store(e,reg,8);
            } else if (reg==15) {
                je(e,0xe58c4000 | off); // SA-110 STM stores pipelined R15
            } else {
                j_load(e,8,reg);
                je(e,0xe58c8000 | off);
            }
            off+=4;
        }
        // A successful VRAM continuation must rejoin BEFORE writeback.
        // At entry j_commit published all ordinary registers. R15 and
        // PSR still live in j_chain, so neither may appear in the list.
        if ((rpc_stream_stm || (!rpc_stream_active && rpc_fast88)) &&
            !s && !user && !(opcode&0x8000)) {
            e->stm_store|=1u<<n;
            e->pixels[n]=(struct j_pixel){pc,opcode,e->at};
        }
        if (update) j_store(e,RN,keep ? 7 : 6);
    } else if (group==5) {
        if (pre) {
            if (advance==4) j_store(e,14,4);
            else {
                je(e,advance ? 0xe2848000 | (advance-4) : 0xe2448004);
                j_store(e,14,8);
            }
        }
        // Fold the pipelined PC correction into the signed displacement.
        // An 8-bit immediate rotated right 30 encodes +/-255 words.
        int32_t delta=((int32_t)(opcode<<8)>>6)+4;
        unsigned loop=!pre && n && pc+delta+4==e->path[0];
        unsigned local=!pre && n+2+(opcode&0xffffff)<J_MAX;
        unsigned split=!loop && cond!=14 && (n<12 || local);
        // A known displacement within a 64 MiB segment leaves all the
        // embedded PSR bits alone. Only wrapping 26-bit branches need BFI.
        unsigned wrap=e->psr==4 && ((pc+8)^(pc+8+delta))>>26;
        // A taken branch with a private exit can include retirement in
        // the displacement. Keep the two additions separate when the
        // first one needs a 26-bit mask or both paths share the exit.
        unsigned folded=!wrap && (cond==14 || split);
        // Straight-line predecessors can leave their PC adjustment
        // for an unconditional branch with a single entry point.
        delta+=(int32_t)advance;
        if (folded) delta+=4;
        unsigned words=(unsigned)(delta<0 ? -delta : delta)>>2;
        unsigned dest=wrap ? 8 : 4;
        if (words<256) {
            je(e,(delta<0 ? 0xe2440f00:0xe2840f00) | (dest<<12) | words);
        } else {
            j_li(e,8,(uint32_t)delta);
            je(e,0xe0840008 | (dest<<12)); // ADD dest,r4,r8
        }
        // Adding whole words already preserves the bottom two bits.
        // In 26-bit mode keep the PSR even on a wrap across 64 MiB.
        if (wrap) {
            je(e,0xe1a08128); // LSR r8,r8,#2
            je(e,0xe7d94118); // BFI r4,r8,#2,#24
        }
        // Repeat only an exact B/Bcc to instruction zero. No CP15 or
        // device accesses can retire here, and j_address checks every
        // store against this physical code page on each iteration.
        if (loop) {
            je(e,0xe6efc07b);              // UXTB r12,r11
            je(e,0xe35c0000 | (2*(n+1))); // CMP r12,#two complete iterations
            je(e,0x224bb000 | (n+1));     // SUBHS r11,r11,#block length
            if (!folded) je(e,0x22844004); // ADDHS r4,r4,#4 (retire branch)
            je(e,0x2a000000 | ((0u-e->at-2)&0xffffff)); // BHS body
            end=1; // not taken or budget exhausted: retire once below
        } else if (split) {
            // A short conditional prefix can continue on the fall-through
            // path. A taken branch leaves with the exact retired count.
            if (!folded) je(e,0xe2844004);
            unsigned to=n+2+(opcode&0xffffff);
            if (local) {
                e->targets|=1u<<to;
                e->skips[n]=e->at;
            }
            j_link_return(e,n+1);
        } else end=1;
        if (cond==14 && folded) return end;
    } else return -1;
    if (cond!=14) {
        // A conditional LDR/LDM into PC can fall through on a failed
        // predicate just like a conditional MOV pc,Rm. Keep loop exits
        // separate because their budget check changes host flags.
        if (end && group>=2 && group<=4) {
            j_link_return(e,n+1);
            end=0;
        }
        j_patch(e,skip);
    }
    // Successful single/multiple PC loads already include retirement.
    if (!(end && group>=2 && group<=4)) je(e,0xe2844004);
    return end;
}

#if defined(RPC_READ_WAY) && !defined(RPC_NO_BRIDGE66)
// A denied primary read can still have an exact grant in the other
// way. Use the saved primary row or recompute the index from the expected
// tag: replacing bits 0..9 with permissions never affects the data hash.
// Preserve r6 (VA) and r7 (possible writeback). Both hits resume BEFORE span
// checks and data loads. A second miss falls through to the normal
// guard exit without publishing translations or touching guest state.
static void j_read_retry(struct j_emit *e,unsigned at,unsigned pending,unsigned saved)
{
    _Static_assert(RPC_READ_WAY==3 && sizeof(mappings[0])==2048,
                   "A32 second read grant offset");
    // Reserve a marker and BX for every remaining guard, even when
    // several share one exit. Bailouts have priority over this retry.
    if (e->at+(saved ? 4 : 7)+pending*2>J_WORDS) return;
    unsigned begin=e->at;
    if (!saved) j_data_index(e,12,9);
    je(e,saved ? 0xe2879a01 : 0xe2899a01); // ADD r9,r7 or r9,#4096
    je(e,0xe1c980d0);         // LDRD r8,r9,[r9]
    je(e,0xe158000c);         // CMP r8,r12
    unsigned back=(at+1)-(e->at+2);
    je(e,0x0a000000 | (back&0xffffff)); // BEQ after the primary guard
    for (unsigned i=begin;i<e->at;++i) e->check[i>>4]|=1u<<(i&15);
}
#endif

// Cold stub only on a stream block's first single-load tag miss.
// Keep r6 (VA), r7 (possible writeback), the chain and all guest state.
// A successful fill returns the backing in r9 and rejoins exactly where
// a primary hit would. Guest flags remain in r4/r5, as for the original
// CMP. A rejection takes the unmodified zero-prefix rollback path.
static void j_stream_load_retry(struct j_emit *e,unsigned at,unsigned pending)
{
    if (e->at+9+pending*2>J_WORDS) return;
    unsigned begin=e->at;
    je(e,0xe92d500f);                 // PUSH {r0-r3,r12,lr}
    je(e,0xe1a0000c);                 // MOV r0,r12 (expected read tag)
    j_li(e,12,(uintptr_t)&rpc_stream_read_page);
    je(e,0xe12fff3c);                 // BLX r12
    je(e,0xe1a09000);                 // MOV r9,r0
    je(e,0xe3500000);                 // CMP r0,#0
    je(e,0xe8bd500f);                 // POP {r0-r3,r12,lr}
    unsigned back=(at+1)-(e->at+2);
    je(e,0x1a000000 | (back&0xffffff)); // BNE after the primary guard
    for (unsigned i=begin;i<e->at;++i) e->check[i>>4]|=1u<<(i&15);
}

// A second write permission can rescue an alternating pair of RAM
// pages. This branch is emitted only in stream mode. A hit returns
// BEFORE the code-alias and span tests. r6 and any writeback survive.
// An unavailable slot, tracked tag or privilege change still exits.
static void j_write_retry(struct j_emit *e,unsigned at,unsigned pending,unsigned saved)
{
    _Static_assert(RPC_WRITE_WAY==4, "write row relative to mappings[1]");
    if (e->at+(saved ? 5 : 8)+pending*2>J_WORDS) return;
    unsigned begin=e->at;
    if (!saved) j_data_index(e,8,9);
    je(e,saved ? 0xe2879b06 : 0xe2899b06); // ADD r9,row,#6144
    je(e,0xe599c000);       // LDR r12,[r9]
    je(e,0xe5999004);       // LDR r9,[r9,#4]
    je(e,0xe158000c);       // CMP r8,r12
    unsigned back=(at+1)-(e->at+2);
    je(e,0x0a000000 | (back&0xffffff));
    for (unsigned i=begin;i<e->at;++i) e->check[i>>4]|=1u<<(i&15);
}

#ifdef RPC_BASE79
// The primary tag mismatch precedes the normal span guard. Validate
// the WHOLE aligned transfer here before any write. rpc_vram_stm checks
// the live privilege, physical VRAM range and descriptor aliases, and
// preserves the same pitch, dirty, touched-byte and guest STM accounting
// as a decoded transfer. The base register remains unmodified on return.
static __attribute__((noipa,used)) unsigned j_vram_stm(uint32_t opcode,
                                                     uint32_t va,uint32_t pc)
{
    uint32_t addr=va&~3u;
    if (!arm.stm_writeback_at_end || (arm.event&0x40) ||
        (addr&1023)+arm_ldm_stm_offset(opcode)>1024 ||
        !rpc_vram_stm(opcode,addr,pc)) return 0;
    ++rpc_batch.native_stm;
    return 1;
}

#endif

// Native continuation for a tracked STR[B] or ordinary STM. r8 is the exact
// virtual tag including privilege, r12 the primary write tag, r9 its
// current backing, r6 the unmodified VA, r7 any pending writeback.
// The only call target is a fixed host function. Save all live caller
// registers and LR. The 24-byte spill keeps the AAPCS stack aligned.
// On success rejoin just AFTER the store, before writeback and PC
// retirement. A failed check commits nothing. In particular it cannot
// turn a tracked RAM or page-table store into a secondary RAM hit.
static unsigned j_pixel_retry(struct j_emit *e,unsigned prefix,unsigned pending)
{
    unsigned stm=e->stm_store&(1u<<prefix);
    if ((!stm && !(e->single_store&(1u<<prefix))) || e->at+18+pending*2>J_WORDS) return 0;
    struct j_pixel p=e->pixels[prefix];
    unsigned begin=e->at;
    je(e,0xe22cc004);                 // EOR r12,r12,#RPC_TRACKED
    je(e,0xe158000c);                 // CMP r8,r12
    unsigned other=e->at;
    je(e,0x1a000000);                 // BNE normal write retry
    je(e,0xe1590001);                 // CMP r9,r1 (active physical code page)
    unsigned alias=e->at;
    je(e,0x0a000000);                 // BEQ ordinary store exit
    je(e,0xe92d500f);                 // PUSH {r0-r3,r12,lr}
    if (stm) {
#ifdef RPC_BASE79
        j_li(e,0,p.source);           // opcode (validated at translation)
        je(e,0xe1a01006);             // MOV r1,r6
        j_li(e,2,p.site);
        j_li(e,12,(uintptr_t)&j_vram_stm);
#else
        // r9 still names the backing from the current tagged write
        // row. CMP above has already excluded the active code page.
        // One MOVW contains the validated r0..r14 list. Replace the
        // former MOVT of the opcode with the live backing argument.
        j_li(e,0,p.source&0x7fff);
        je(e,0xe1a01006);             // MOV r1,r6
        j_li(e,2,p.site);
        je(e,0xe1a03009);             // MOV r3,r9
        j_li(e,12,(uintptr_t)&rpc_stm_page80);
#endif
    } else {
        j_load(e,2,p.source);
        je(e,0xe1a00009);             // MOV r0,r9
        je(e,0xe1a01006);             // MOV r1,r6
        j_li(e,3,p.site);
        j_li(e,12,(uintptr_t)&rpc_pixel_write);
    }
    je(e,0xe12fff3c);                 // BLX r12
    je(e,0xe3500000);                 // CMP r0,#0
    je(e,0xe8bd500f);                 // POP {r0-r3,r12,lr}
    unsigned back=p.resume-(e->at+2);
    je(e,0x1a000000|(back&0xffffff)); // BNE resume
    j_patch(e,alias);
    unsigned reject=e->at;
    je(e,0xea000000);                 // B ordinary store exit
    j_patch(e,other);
    for (unsigned i=begin;i<e->at;++i) e->check[i>>4]|=1u<<(i&15);
    return reject;
}

// Append only to the cold tag-miss path. A32 MOV Rn,pc captures the
// address two words ahead (the BNE below). The shared routines return
// with Z clear on success. A rejected operation falls through to the
// original guard with its exact prefix. A successful read rejoins BEFORE
// rotation, span and restore checks. A successful store rejoins AFTER the
// memory access, but BEFORE writeback, PC retirement and subsequent ops.
static void j_retry88(struct j_emit *e,unsigned at,unsigned n,unsigned pending)
{
    unsigned begin=e->at, dest;
    if (e->read_tag&(1u<<n)) {
        if (begin+3+pending*2>J_WORDS) return;
        dest=at+1;
        je(e,0xe1a0800f);                 // MOV r8,pc
        je(e,0xe24ef000 | J_READ_DELTA88);
    } else if ((e->single_store|e->stm_store)&(1u<<n)) {
        if (begin+6+pending*2>J_WORDS) return;
        struct j_pixel p=e->pixels[n];
        unsigned source=e->stm_store&(1u<<n) ? p.source&0x7fff :
                        0x8000|(p.source<<1)|(p.site&1u);
        dest=p.resume;
        j_li(e,8,source);
        j_li(e,12,p.site&~3u);
        je(e,0xe1a0900f);                 // MOV r9,pc
        je(e,0xe24ef000 | J_STORE_DELTA88);
    } else return;
    unsigned back=dest-(e->at+2);
    je(e,0x1a000000 | (back&0xffffff));   // BNE resume
    for (unsigned i=begin;i<e->at;++i) e->check[i>>4]|=1u<<(i&15);
}

// Finish a native body before publishing it. MOVW encodes bit 10 for
// a short form. Earlier conditional exits and guards keep their own
// counts and always take precedence over this final return.
static void j_finish(struct j_emit *e,unsigned result)
{
    j_commit(e,0);
    // Only straight-line fall-through uses the decoder hint. The first
    // unsupported word remains outside the block and is fetched live.
    if (result<128) j_link_return(e,result);
    else {
        je(e,(result<256 ? 0xe3a0c000 : 0xe300c000) | result);
        j_slow_return(e);
    }
    for (unsigned i=0;i<e->guards;) {
        unsigned prefix=e->guard[i]>>16;
        unsigned at=e->guard[i++]&65535;
        j_patch(e,at);
#if defined(RPC_READ_WAY) && !defined(RPC_NO_BRIDGE66)
        if (!rpc_stream_active && (e->read_tag&(1u<<prefix)))
            j_read_retry(e,at,1+e->guards-i,e->saved_row&(1u<<prefix));
#endif
        if (!rpc_stream_active && rpc_fast88)
            j_retry88(e,at,prefix,1+e->guards-i);
        if (!prefix && rpc_stream_load && rpc_stream_active &&
            (e->single_read&e->read_tag&1u))
            j_stream_load_retry(e,at,1+e->guards-i);
        if (e->write_tag&(1u<<prefix)) {
            unsigned reject=j_pixel_retry(e,prefix,1+e->guards-i);
            j_write_retry(e,at,1+e->guards-i,e->saved_row&(1u<<prefix));
            if (reject) j_patch(e,reject);
        }
        // A span, restore or other guard for this same operation
        // must never branch back to the read path.
        while (i<e->guards && (e->guard[i]>>16)==prefix)
            j_patch(e,e->guard[i++]&65535);
        // Bit 11 hands a single failed read directly to arm_exec. Prefix
        // zero must keep the original chain rollback protocol. Grouped
        // transfers and all other guards retain the generic path.
        if (prefix && (e->single_read&(1u<<prefix)))
            je(e,0xe300c880 | prefix); // MOVW r12,#2048+128+prefix
        else if (rpc_stream_active && prefix && (e->single_store&(1u<<prefix)))
            je(e,0xe304c080 | prefix); // MOVW r12,#16384+128+prefix
        else if (prefix && (e->taken_swi&(1u<<prefix)))
            je(e,0xe301c080 | prefix); // MOVW r12,#4096+128+prefix
        else if (!rpc_stream_active && prefix && (e->restore&(1u<<prefix)))
            je(e,0xe302c080 | prefix); // MOVW r12,#8192+128+prefix
        else if (prefix && (e->control&(1u<<prefix)))
            je(e,0xe3a0c0c0 | prefix); // MOV r12,#192+prefix (planned AL tail)
        else je(e,0xe3a0c080 | prefix);
        j_slow_return(e);
    }
}

// Capture a complete emitter boundary BEFORE the next guest op. Never
// split a fused group, a writeback or an ALU/PC commit. Internal Bcc
// fixups have not yet been applied: in a short form all taken branches
// leave with their exact retired prefix, even if the full form rejoins.
// The compiler never advances past a back edge.
static void j_prefix(struct j_emit *p,const struct j_emit *e,unsigned n)
{
    memcpy(p,e,offsetof(struct j_emit,code)+e->at*sizeof(uint32_t));
    memcpy(p->guard,e->guard,e->guards*sizeof(unsigned));
    if (e->single_store || e->stm_store) memcpy(p->pixels,e->pixels,n*sizeof(*e->pixels));
    j_finish(p,1024|n);
}

#include "rpc_short82.h"
#include "rpc_four83.h"
#ifdef J_COMPACT86
#include "rpc_length86.h"
#endif
#include "rpc_region78.h"
#ifdef RPC_HOT80
#include "rpc_trace80.h"
#endif
#if defined(RPC_V81) && !defined(RPC_NO_WIDE81)
#include "rpc_register81.h"
#endif
#if defined(RPC_V84) && !defined(RPC_NO_CARRY84)
#include "rpc_carry84.h"
#endif
#ifdef RPC_CARRY85
#include "rpc_carry85.h"
#endif

static __attribute__((noinline,cold,used,section("rpc_build"))) void j_compile(struct j_block *block,
        unsigned slot,uint32_t pc,const uint32_t *src)
{
    // A pipelined PC increment here can carry into I/F. Never publish
    // a 26-bit entry on this page, even while the IRQ line is quiet.
    // Each body stays within one page. Successor keys include the ISA
    // width and the chain rejects a count of zero before using the cell.
    if (cpsr==15 && pc>=0x03fffc00u) { block->heat=128; return; }
    struct j_emit e,part[J_CUTS82];
    unsigned cut[J_CUTS82]={0};
#ifdef J_COMPACT86
    struct j_split86 split[2]={{0}};
#endif
    memset(&e,0,offsetof(struct j_emit,code));
    e.psr=cpsr==15 ? 4 : 5;
    const uint32_t *base=src-((pc>>2)&255);
    unsigned rom=rpc_rom_base && (uintptr_t)src-(uintptr_t)rpc_rom_base<rpc_rom_bytes;
    unsigned trace=0, n=0, decode_tail=0, predicted=0;
    uint32_t cursor=pc, link=0;
#ifdef RPC_HOT80
    unsigned hot80=0;
    const struct j_vote80 *vote=j_votes80+slot;
#endif
    // At most 64 words per operation (including a 16-register transfer).
    // Stay entirely within the current subpage or return to the decoder.
    while (n<J_MAX && (pc^cursor)<1024 && e.at<=J_BODY-80) {
        // A cut is never inside a fused group, writeback or PC commit.
        unsigned which=j_cut82(cut,n,e.at);
#ifdef J_COMPACT86
        if (which<2) split[which]=j_split86(&e);
        else if (which==J_CUTS82) which=j_extra86(split,n,e.at);
#endif
        if (which<J_CUTS82) {
            j_prefix(&part[which],&e,n);
            cut[which]=n;
        }
        unsigned offset=(cursor>>2)&255;
        uint32_t opcode=base[offset];
#ifdef RPC_HOT80
        // Re-decode live bytes. A stale prediction across an alias or
        // remap can select a guard, but cannot supply an instruction.
        unsigned take80=!hot80 && vote->ready && vote->key==block->key &&
                vote->site==cursor && vote->opcode==opcode && !e.targets && n+1<J_MAX &&
                (vote->target^pc)<1024 && (vote->target&1023)<1016 &&
                !(link && opcode==0xe1a0f00e) && rpc_edges77();
        if (take80) {
            for (unsigned i=0;i<n;++i) if (e.path[i]==vote->target) take80=0;
        }
        if (take80 && (opcode>>28)<14) {
            if (!trace && !rom) {
                block->trusted=NULL;
                rpc_watch_code(j_watch+slot,base,&block->trusted);
                if (!block->trusted) take80=0;
            }
            if (take80) {
                e.starts[n]=e.at;
                e.path[n]=cursor;
                j_taken80(&e,cursor,vote->target,n,opcode>>28);
                ++n;
                cursor=vote->target;
                link=0;
                hot80=trace=predicted=1;
                ++rpc_trace80.direct;
                continue;
            }
        }
#endif
        // A straight-line leaf call can return within this same trace.
        // Discard the known LR at any possible join or writer, including
        // predicated writes, writeback, multiply, LDM and a second load.
        // Only the address bits matter for MOV pc,lr without S. Never
        // substitute across the 26-bit pipeline wrap at the end of a page.
        if (e.targets&(1u<<n)) link=0;
        if (link && opcode==0xe1a0f00e && offset<254)
            opcode=0xea000000u | (((link-cursor-8)>>2)&0xffffff);
        unsigned group=(opcode>>25)&7;
        if (group==5) {
            if (opcode&(1u<<24)) link=(opcode>>28)==14 && offset<253 ? cursor+4 : 0;
        } else if (RN==14 || RD==14 || (group==4 && (opcode&0x4000))) link=0;
        unsigned alu=group==1 || (!group && (opcode&0x90)!=0x90);
        // PC reads and 26-bit carry into status must observe every step.
        unsigned product=!group && (opcode&0x90)==0x90 && j_multiply(opcode);
#if defined(RPC_V81) && !defined(RPC_NO_WIDE81)
        if (alu && !e.pending && !e.targets && !link && offset<254) {
            unsigned run=j_register81(&e,part,cut,base+offset,n,offset,cursor);
            if (run) { n+=run; cursor+=4*run; continue; }
        }
#endif
#if !defined(RPC_CHAIN77) && !defined(RPC_BASE78)
        if (group==5 && (opcode>>28)<14 && !(opcode&(1u<<24)) &&
            !e.targets && !(block->other&J_TRACE) && rpc_edges77()) {
            unsigned count=j_join79(&e,base+offset,n,offset,cursor);
#if defined(RPC_V84) && !defined(RPC_NO_CARRY84)
            if (!count) count=j_join84(&e,base+offset,n,offset,cursor,cut);
#endif
            if (count) {
                n+=count;
                cursor+=4*count;
                link=0;
                continue;
            }
        }
#endif
#ifndef RPC_CHAIN77
#ifdef RPC_CARRY85
        if (e.pending && (e.dirty || e.flags) && offset<253 && !e.targets && n+1<J_MAX &&
            !(block->other&J_TRACE) && (group==2 || group==5 || group==7) && rpc_edges77()) {
            unsigned start=e.at;
            if (j_carry85(&e,opcode,n,cursor)) {
                e.starts[n]=start;
                e.path[n++]=cursor;
                cursor+=4;
                continue;
            }
        }
#endif
        unsigned carry=e.dirty;
#if defined(RPC_V84) && !defined(RPC_NO_CARRY84)
        // A compare can leave only live NZCV, with no dirty GPR.
        carry|=e.flags;
#endif
        if (e.pending && carry && offset<253 && !e.targets && n+1<J_MAX &&
            !(block->other&J_TRACE) && (group==5 || (alu && RD==15))) {
            unsigned start=e.at;
#if defined(RPC_V84) && !defined(RPC_NO_CARRY84)
            if ((opcode>>24)==0xeb && j_call84(&e,opcode,n,cursor)) {
                e.starts[n]=start;
                e.path[n++]=cursor;
                goto follow78;
            }
            unsigned flags_only=e.flags && !e.dirty;
#endif
            unsigned moved=j_branch78(&e,opcode,n,cursor);
            if (moved) {
#if defined(RPC_V84) && !defined(RPC_NO_CARRY84)
                rpc_batch.flags84+=flags_only;
#endif
                ++rpc_branches78;
                e.starts[n]=start;
                e.path[n++]=cursor;
                if (moved==2) { cursor+=4; continue; }
                goto follow78;
            }
        }
#endif
        unsigned advance=0;
        if ((!alu && !product) || RD==15 || RN==15 || (!group && RM==15) ||
            (e.targets&(1u<<n)) || offset>=254) {
            // An unconditional MOV pc,Rm replaces the entire address
            // before any exit. At the top of the grant an increment
            // could carry into the 26-bit status and must still run.
            unsigned replace=offset<254 && (opcode&0xfffffff0)==0xe1a0f000 && RM!=15;
            if (offset<254 && (opcode>>25)==0x75 && !(e.targets&(1u<<n)))
                advance=e.pending;
            j_commit(&e,replace || advance);
        }
        unsigned at=e.at;
        e.path[n]=cursor;
        e.starts[n]=at;
        // A join can have several incoming flag states. A carry from
        // pipelined PC advancement may also reach NZCV at a 26-bit wrap.
        if (e.targets&(1u<<n)) e.forwarded=e.apsr=0;
        if (offset>=254) e.apsr=0;
        if (group==2) {
            // In the stream profile keep each STR independently guarded.
            // A fused group has no safe continuation after just one pixel.
            unsigned count=rpc_stream_active && !(opcode&(1u<<20)) ? 0 :
                           j_mem_group(&e,base+offset,n,offset);
            if (!count && !rpc_stream_active && (opcode&(1u<<20))) count=j_update(&e,base+offset,n,offset);
            if (!count && !rpc_stream_active && (opcode&0xfff00fff)==0xe4800004) {
                count=j_stream(&e,base+offset,n,offset);
                if (count) link=0;
            }
            if (count) {
                for (unsigned i=1;i<count;++i) {
                    if (((base[offset+i]>>12)&15)==14) link=0;
                    e.path[n+i]=cursor+4*i;
                }
                n+=count;
                cursor+=4*count;
                continue;
            }
        }
        // A status update is a commit point, but it need not end the
        // translation. RD==15 ensured j_commit before j_status.
        if (alu && RD==15 && j_status(&e,opcode,n)) {
            ++n;
            cursor+=4;
            continue;
        }
        // SWIs, coprocessor operations and PSR returns must still enter
        // the full decoder on the taken path. A failed predicate retires
        // without changing anything except PC. The prefix is committed
        // above, including the flags needed to evaluate this predicate.
        unsigned cond=opcode>>28;
        unsigned user_return=e.psr==4 &&
            (((opcode&0x0ffffff0)==0x01b0f000 && RM!=15) ||
             (group==4 && (opcode&0x00508000)==0x00508000));
        if (cond<14 && !user_return && (group>=6 || (group==4 && (opcode&(1u<<22))) ||
                        (alu && RD==15 && (opcode&(1u<<20))))) {
            j_restore(&e);
            j_guard(&e,cond,n);
            if (((opcode>>24)&15)==15) e.taken_swi|=1u<<n;
            je(&e,0xe2844004);
            ++n;
            cursor+=4;
            continue;
        }
        if (product) {
            j_product(&e,opcode);
            ++n;
            cursor+=4;
            continue;
        }
        // MOV lr,pc is the usual setup for an indirect call. Store
        // the complete pipelined PC including the 26-bit status.
        if (opcode==0xe1a0e00f) {
            j_store(&e,14,4);
            // MOV lr,pc followed by an unconditional MOV pc,Rm. Keep
            // the entire link value. The return overwrites the address,
            // so the intermediate increment is dead away from a wrap.
            // Admit only a straight-line pair with room for both words.
            if (offset<253 && n+1<J_MAX && !(e.targets&(1u<<(n+1))) &&
#ifdef RPC_HOT80
                !(vote->ready && vote->site==cursor+4) &&
#endif
                (base[offset+1]&0xfffffff0)==0xe1a0f000 && (base[offset+1]&15)!=15) {
                unsigned rm=base[offset+1]&15;
                e.starts[n+1]=e.at;
                e.path[n+1]=cursor+4;
                if (rm==14) je(&e,0xe1a08004); // MOV r8,r4
                else if (e.forwarded!=rm+1) j_load(&e,8,rm);
                j_pc(&e,1);
                n+=2;
                break;
            }
            je(&e,0xe2844004);
            if (e.forwarded==15) e.forwarded=0;
            ++n;
            cursor+=4;
            continue;
        }
        int result=alu ? j_alu(&e,opcode,n) : j_one(&e,opcode,n,cursor,advance);
        if (result<0) { e.at=at; decode_tail=1; break; }
        ++n;
        if (!result) { cursor+=4; continue; }
#ifdef RPC_HOT80
        if (take80) {
            if (!trace && !rom) {
                block->trusted=NULL;
                rpc_watch_code(j_watch+slot,base,&block->trusted);
                if (!block->trusted) break;
            }
            j_indirect80(&e,vote->target,n);
            cursor=vote->target;
            hot80=trace=predicted=1;
            link=0;
            ++rpc_trace80.indirect;
            continue;
        }
#endif
#ifndef RPC_CHAIN77
follow78: ;
#endif
        // Treat the observed value of Rm at compilation as a prediction,
        // never as authority. The register may have changed even in this
        // very prefix, so validate the retired R15 unconditionally. Limit
        // speculative expansion to one edge plus a possible loop closure.
        unsigned indirect=(opcode&0xfffffff0)==0xe1a0f000 && RM!=15;
        // Keep grant-end pipeline carries and code first seen under a
        // pending interrupt on the ordinary, fully linked path.
        if (indirect && (offset>=254 || arm.event || !rpc_edges77())) break;
        if (!indirect && (opcode>>25)!=0x75) break;
        if (n>=J_MAX || (block->other&J_TRACE)) break;
        cursor=indirect ? arm.reg[RM]&arm.r15_mask : cursor+8+((int32_t)(opcode<<8)>>6);
        if ((pc^cursor)>=1024) break;
        unsigned i=0;
        while (i<n && e.path[i]!=cursor) ++i;
        if (indirect) {
            unsigned off=((cursor>>2)&255)+2;
            // Admit straight self loops on previously validated linear
            // bodies (including snapshots). No new word can be reached.
            // New targets are strictly limited to read-only ROM.
            unsigned loop=cursor==pc && (predicted || (!trace && !e.targets && !e.guards));
            if (off>255 || (!loop && (!rom || predicted || i<n))) break;
            if (!loop) {
                // Amortize the guard only on short, straight return paths.
                // Keep branch-heavy targets on their trained dispatch links.
                unsigned k=off-2, end=k+(J_MAX-n);
                for (; k<256 && k<end; ++k) {
                    unsigned word=base[k];
                    if ((word&0xfffffff0)==0xe1a0f000 && (word&15)!=15) break;
                    if ((word>>28)!=14 || ((word>>25)&7)>=4 ||
                        ((word>>12)&15)==15) { k=256; break; }
                }
                if (k>=256 || k>=end) break;
            }
            // r3 = page | permission (two bits). EOR then discard
            // both low bits and, in 26-bit mode, the embedded PSR.
            // Compare all remaining bits, including the virtual page.
            je(&e,0xe0248003);  // EOR r8,r4,r3
            je(&e,e.psr==4 ? 0xe7f78158 : 0xe1a08128); // UBFX #2,#24 or LSR #2
            je(&e,0xe3580000|off); // CMP r8,#pipelined_word
            if (loop) {
                unsigned reject=e.at;
                je(&e,0x1a000000);  // BNE normal exit
                je(&e,0xe6efc07b);  // UXTB r12,r11
                je(&e,0xe35c0000 | (2*n));
                je(&e,0x224bb000 | n);
                je(&e,0x2a000000 | ((0u-e.at-2)&0xffffff)); // BHS body
                j_patch(&e,reject);
                break;
            }
            je(&e,0x13e0c000 | (255-n)); // MVNNE r12,#(255-n)
            je(&e,0x112fff1e);           // BXNE lr
            e.apsr=e.forwarded=link=0;
            predicted=1;
        } else if (i<n) break;
        if (!trace && !rom) {
            block->trusted=NULL;
            rpc_watch_code(j_watch+slot,base,&block->trusted);
            if (!block->trusted) break;
        }
        trace=1;
    }
    // Do not rebuild a one-word prefix on every visit. Retry eventually
    // because a writable code page can change without changing the VA.
    // Single-word branches and returns can link two hot neighbours.
    // Keep the 26-bit PSR checks even for these return-only stubs.
    if (!n || (n==1 && ((src[0]>>25)&7)!=5 &&
               (src[0]&0xfffffff0)!=0xe1a0f000 &&
               !(e.psr==4 && ((src[0]&0xfffffff0)==0xe1b0f000 ||
                              (src[0]&0xfe508000)==0xe8508000)))) { block->heat=128; return; }
    j_finish(&e,n | (decode_tail ? 192 : 0));
    // A short forward Bcc may rejoin this block if its first target op
    // cannot guard. In that case the last retired PC remains reconstructible
    // even on a later grant failure. Return skipped words to the budget:
    // each block starts with <=200, the total refund is at most J_MAX,
    // and a completed lap always consumes at least one instruction.
    for (unsigned i=0;i<n;++i) {
        unsigned at=e.skips[i];
        if (!at) continue;
        unsigned d=(base[(e.path[i]>>2)&255]&0xffffff)+1, target=i+1+d;
        if (target>=n || e.path[target]!=e.path[i]+4*(d+1)) continue;
        if (e.guarded & (1u<<target)) continue;
        e.code[at]=0xe28bb000 | d; // ADD r11,r11,#skipped
        e.code[at+1]=0xea000000 | ((e.starts[target]-at-3)&0xffffff);
    }
#ifndef RPC_CHAIN77
#ifdef RPC_HOT80
    if (!hot80)
#endif
    if (!decode_tail) j_region78(&e,base,n);
#endif
    const unsigned full=(e.at*4+J_UNIT-1)/J_UNIT;
    unsigned units=full, start[2]={0,0};
    for (unsigned k=0;k<2;k++) {
        if (!cut[k] || cut[k]>=n) continue;
        unsigned extra=(part[k].at*4+J_UNIT-1)/J_UNIT;
        // Bound extra storage per owner and keep all forms together.
#ifdef RPC_TAIL84
        // When an 8..11-op copy includes a load/store retry it often
        // loses the seven-cell contest against the small copy. Allow up
        // to five more cells for that case, never cross the RX page.
        const unsigned cap84=(k==1 && start[0]) ? 12 : 7;
        if (units+extra>J_PER_PAGE || units+extra>full+cap84) continue;
#else
        if (units+extra>J_PER_PAGE || units+extra>full+7) continue;
#endif
#if defined(RPC_V82) && !defined(RPC_NO_SHORT82)
#ifdef J_COMPACT86
        unsigned packed=k==1 ? j_pack86(part,cut,n,J_PER_PAGE-units,k,split[k]) : 0;
        if (packed) extra=packed;
        else
#endif
        if (k==1 && cut[2] && cut[2]<n) extra=j_pack82(part,cut,n,J_PER_PAGE-units);
#endif
        start[k]=units;
        units+=extra;
    }
#if defined(RPC_V83) && !defined(RPC_NO_FOUR83)
    if (start[0] && cut[0]<7) {
        // Give every existing form priority, including 8..19. Insert
        // any extra cells immediately before the optional large entry.
        unsigned extra=0;
#ifdef J_COMPACT86
        unsigned old=(part[0].at*4+J_UNIT-1)/J_UNIT;
        unsigned packed=j_pack86(part,cut,n,J_PER_PAGE-units+old,0,split[0]);
        if (packed) extra=packed-old;
        else
#endif
        if (!rpc_stream_active) extra=j_pack83(part,cut,n,J_PER_PAGE-units);
        if (start[1]) start[1]+=extra;
        units+=extra;
    }
#endif
    if (!j_pool) {
        if (sysconf(_SC_PAGESIZE)!=4096) goto unavailable;
        j_pool=mmap(NULL,J_PAGES*4096u,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
        if (j_pool==MAP_FAILED) { j_pool=NULL; goto unavailable; }
    }
    if ((j_head%J_PER_PAGE)+units>J_PER_PAGE)
        j_head+=J_PER_PAGE-(j_head%J_PER_PAGE);
    j_head%=J_PER_PAGE*J_PAGES;
    unsigned index=j_head/J_PER_PAGE;
#ifdef RPC_CACHE85
    if (!(j_head%J_PER_PAGE)) {
        index=j_recycle85(index);
        j_head=index*J_PER_PAGE;
    }
#endif
    struct j_page *owners=&j_pages[index];
    if (!(j_head%J_PER_PAGE)) {
        for (unsigned i=0;i<owners->used;i++) {
            struct j_block *old=j_cache+owners->slot[i];
            if (old->count && old->cell/J_PER_PAGE==index) {
                rpc_unlink(&j_watch[old-j_cache]);
                old->count=0;
                old->heat=J_HEAT;
                ++rpc_batch.evictions;
#ifdef RPC_CACHE85
                ++rpc_batch.pool85;
#endif
            }
        }
        owners->used=0;
    }
    uint32_t *dst=j_pool + j_head*(J_UNIT/4);
    void *page=j_pool + index*(4096/4);
    if (mprotect(page,4096,PROT_READ|PROT_WRITE)) goto unavailable;
    memcpy(dst,e.code,e.at*4);
    uint32_t forms[2]={UINT32_MAX,UINT32_MAX};
    for (unsigned k=0;k<2;k++) if (start[k]) {
        memcpy(dst+start[k]*(J_UNIT/4),part[k].code,part[k].at*4);
        forms[k]=((j_head+start[k])<<16)|cut[k];
    }
    if (mprotect(page,4096,PROT_READ|PROT_EXEC)) goto unavailable;
    __builtin___clear_cache((char *)dst,(char *)(dst+units*(J_UNIT/4)));
    // All unsealed code gets a snapshot. Watched RAM may skip the
    // byte comparison only while the watch is active. Never omit the exact
    // fetch permission and backing page check (including on remap).
    if (rom) block->trusted=base;
    if (trace) memcpy(j_snapshot[slot],e.path,n*4);
    else if (!rom) {
        block->trusted=NULL;
        memcpy(j_snapshot[slot],src,n*4);
        rpc_watch_linear(j_watch+slot,base,&block->trusted);
    }
    if (!rom && block->trusted) {
        // e.path also includes folded pairs, grouped accesses and the
        // noncontiguous targets of B/BL. Literals are read live. The
        // 1 KiB offset is identical for all VAs mapping this backing.
        uint32_t regions=0;
        for (unsigned i=0;i<n;++i) regions |= rpc_watch_bit(e.path[i]);
        rpc_watch_regions(j_watch+slot,regions);
    }
    _Static_assert((J_UNIT==64 || J_UNIT==128) && J_PAGES*4096==RPC_PROBE_BYTES &&
                   __atomic_always_lock_free(2,0), "sampling map");
    __atomic_store_n(&rpc_probe_base,(uintptr_t)j_pool,__ATOMIC_RELAXED);
    // Each probe mask describes 16 A32 words even in a 128-byte cell.
    // Skip unused alignment padding. Only executable words are sampled.
    unsigned scale=J_UNIT/64;
    for (unsigned i=0;i*16<e.at;++i)
        __atomic_store_n(&rpc_probe_grants[j_head*scale+i],e.check[i],__ATOMIC_RELAXED);
    for (unsigned k=0;k<2;k++) if (start[k])
        for (unsigned i=0;i*16<part[k].at;i++)
            __atomic_store_n(&rpc_probe_grants[(j_head+start[k])*scale+i],part[k].check[i],__ATOMIC_RELAXED);
    j_table.short_form[slot]=(struct j_parts){forms[0],forms[1]};
    owners->slot[owners->used++]=(uint16_t)slot;
    block->cell=(uint16_t)j_head;
#ifdef RPC_CACHE85
    // An updated body must earn its own marks, even with the same key.
    j_recent85[slot]=0;
    unsigned bucket=((pc>>2)^(pc>>14))&4095;
    rpc_batch.rebuilt85+=j_history85[bucket]==block->key;
    j_history85[bucket]=block->key;
#endif
    block->other=j_secondary(block->link,trace);
    j_head+=units;
    block->count=n;
#ifdef RPC_DISPATCH85
    j_table.entry85[j_bucket85(pc)]=slot;
#endif
    ++rpc_batch.blocks;
    return;
unavailable:
    rpc_unlink(j_watch+slot);
    rpc_batch.no_native=1;
    fputs("Native code storage unavailable, continuing with decoded instructions.\n",stderr);
}

// One AAPCS frame covers a whole run of linked native bodies. r0-r5 are
// live across a hit. r10 carries the descriptor, r11 the number of
// links traversed and remaining budget (8 bits each). A body can
// consume at most 200 guest instructions, including its in-block back edges.
// r12 returns n-256 for a link or the full side-exit code. A native body
// may call wrappers for tracked stores or a checked plain-memory read.
// The latter may fill a read slot and mark a page-table page. It never
// changes guest mappings or the fetch grant. No MMIO or writes to the executing
// physical page can retire in a native body. Validate the entire target,
// grant and backing data before every indirect transfer, even on a hit.
// The sole chain target is a bounded *host* cell in the published code
// pool. On two hint misses, check the exact four-way set in place.
// An absent, cold or revoked destination still returns to C.
_Static_assert(offsetof(struct j_block,trusted)==4 &&
               offsetof(struct j_block,link)==8 && offsetof(struct j_block,cell)==10 &&
               offsetof(struct j_block,count)==12 && offsetof(struct j_block,fetch)==13 &&
               offsetof(struct j_block,other)==14 &&
               J_UNIT*65536u==RPC_PROBE_BYTES && J_MAX==24 && J_SETS==4096 && J_WAYS==4 &&
               J_TRACE==0x8000 && J_PAGES<=2048 &&
               offsetof(struct j_block,heat)==14,
               "A32 linked block layout");

#define J_FUNCTION80 j_chain
#include "rpc_chain80.h"
#undef J_FUNCTION80
#ifdef RPC_HOT80
#define J_RECORD80 1
#define J_FUNCTION80 j_record80
#include "rpc_chain80.h"
#undef J_FUNCTION80
#undef J_RECORD80
#endif

#undef J_TEXT
#undef J_TEXT_
#undef J_SLOW_DELTA
#undef J_STORE_DELTA88
#undef J_READ_DELTA88
static __attribute__((noinline,cold)) struct j_block *j_replace(
        uint32_t key,uint32_t pc,unsigned h)
{
    struct j_block *set=j_cache + h*J_WAYS;
    // Prefer empty or deferred entries. Give warming entries the same
    // round-robin protection as published ones: otherwise several new
    // targets cycling through a formerly hot set continually replace the
    // same cold way and none ever reaches the translation threshold.
    unsigned victim=j_hand[h];
#ifdef RPC_CACHE85
    victim=j_victim85(h,victim);
#else
    for (unsigned i=0;i<J_WAYS;i++) {
        unsigned way=(i+victim)&(J_WAYS-1);
        if (!set[way].count && (!set[way].key || set[way].heat>=J_HEAT)) {
            victim=way;
            break;
        }
    }
#endif
    j_hand[h]=(victim+1)&(J_WAYS-1);
    struct j_block *b=set+victim;
#ifdef RPC_HOT80
    j_votes80[b-j_cache]=(struct j_vote80){0};
#endif
    if (b->count) ++rpc_batch.evictions;
    rpc_unlink(j_watch+(b-j_cache));
    *b=(struct j_block){.key=key,.fetch=rpc_entry(pc,0)-mappings[0],.heat=J_HEAT};
    return b;
}

// Classify the next instruction on selected exits while sampling only.
// Never populate a missing grant, read a device or use stale block data.
static __attribute__((noinline,cold,used,section("rpc_exit_probe"))) void j_exit_class(unsigned reason)
{
    unsigned addr=PC, category=7;
    const struct mapping *m=rpc_entry(addr,0);
    if (m->tag==rpc_tag(addr)) {
        unsigned op=m->base[(addr>>2)&255], group=(op>>25)&7;
        if ((op&0x0f000000)==0x0f000000) category=0;
        else if ((reason==3 || reason==5) && j_signed_half(op)) category=3;
        else if (rpc_psr_tail(op)) category=1;
        else if ((group==4 && (op&0x00508000)==0x00508000) ||
                 (group<=1 && (op&0x0010f000)==0x0010f000)) category=2;
        else if (group==2 || group==3) category=op&(1u<<20) ? 3 : 4;
        else category=group==4 ? 5 : 6;
    }
    if (reason>=3) {
        ++rpc_stream_exits[category];
        // A subset of the existing systematic sample, never a new
        // guest fetch. Include missing grants in the residual bucket.
        if (reason==5)
            ++rpc_stream_empty[category>=3 && category<=5 ? category-3 : 3];
        if (category==4) rpc_sample_store(addr,m->base[(addr>>2)&255],reason==4);
    }
    else ++rpc_probe.exit[reason][category];
}

// After warm-up replacement is uncommon. Keep the four tag checks
// inline, with neither a loop counter nor replacement state on a hit.
static inline __attribute__((always_inline)) struct j_block *j_lookup(
        uint32_t key,uint32_t pc)
{
    unsigned h=((pc>>2) ^ (pc>>13) ^ (pc>>21)) & (J_SETS-1);
    struct j_block *set=j_cache + h*J_WAYS;
    if (set[0].key==key) return set;
    if (set[1].key==key) return set+1;
    if (set[2].key==key) return set+2;
    if (set[3].key==key) return set+3;
    return j_replace(key,pc,h);
}

#ifdef RPC_DISPATCH85
// Seeded by publication; refresh on C dispatch conflicts. No pointer to
// executable memory escapes. An evicted or aliased prediction must still
// pass the normal heat, permission, budget and code checks below.
static inline __attribute__((always_inline)) struct j_block *
j_entry85(uint32_t key,uint32_t pc)
{
    unsigned h=j_bucket85(pc);
    struct j_block *b=j_cache+j_table.entry85[h];
    unsigned hit=b->key==key;
    if (__builtin_expect(rpc_exitmask81!=0,0)) {
        ++rpc_batch.probes85;
        rpc_batch.hits85+=hit;
    }
    if (__builtin_expect(hit,1)) return b;
    b=j_lookup(key,pc);
    if (b->count) j_table.entry85[h]=b-j_cache;
    return b;
}
#else
#define j_entry85 j_lookup
#endif

#ifdef RPC_DISPATCH89
unsigned rpc_entries89,rpc_hits89;
// The vector and its literal are read afresh by rpc_bridge83. The
// *resulting* PC and ISA width can often select a descriptor without a
// four-way probe. No permission, code address or length is cached here.
// The key check also rejects an evicted slot. The common entry below
// still handles heat, grant, budget, publication and code validation.
static inline __attribute__((always_inline)) struct j_block *
j_restart89(uint32_t key,uint32_t pc,unsigned direction)
{
    uint16_t *hint=j_table.restart89+direction;
    struct j_block *b=j_cache+*hint;
    unsigned hit=b->key==key;
    if (__builtin_expect(rpc_exitmask81!=0,0)) {
        ++rpc_entries89;
        rpc_hits89+=hit;
    }
    if (__builtin_expect(hit,1)) return b;
    b=j_lookup(key,pc);
    *hint=(uint16_t)(b-j_cache);
    return b;
}
#endif

// Outside arm_exec. Never do a replacing lookup, translate a page,
// update a link or compile code here. Skip revoked non-linear traces,
// whose storage contains PCs rather than instruction words.
int rpc_rewatch_destination(uint32_t pc,const uint32_t *base,int enable)
{
    unsigned h=((pc>>2) ^ (pc>>13) ^ (pc>>21)) & (J_SETS-1);
    for (unsigned way=0;way<J_WAYS;way++) {
        unsigned i=h*J_WAYS+way;
        struct j_block *b=j_cache+i;
        if ((b->key&~1u)!=(pc|2) || !b->count || b->count>J_MAX ||
            (b->other&J_TRACE)) continue;
        if (rpc_retry_snapshot(j_watch+i,&b->trusted,base,j_snapshot[i],
                               (pc>>2)&255,b->count,enable)) return 1;
    }
    return 0;
}

// A remap must reject a trusted ROM or watched RAM backing. A revoked
// trace has no linear snapshot. Only exact linear matches count toward
// a possible retry, and only on C entry, never in the A32 link loop.
static inline int j_valid(struct j_block *b,unsigned slot,const uint32_t *base,
                          const uint32_t *src,unsigned n)
{
    if (b->trusted) return b->trusted==base;
    if ((b->other&J_TRACE) || memcmp(src,j_snapshot[slot],n*4)) return 0;
    rpc_confirm_linear(j_watch+slot,base,&b->trusted);
    return 1;
}

// Low register: completed budget. High register: a validated AL or
// taken SWI tail, zero for standard decode or 1 to return a failed single
// read to arm_exec. No AL instruction can equal the scalar sentinel.
// Full slices and pending interrupts always publish the last native PC.
enum { J_SCALAR_READ = 1 };
#include "rpc_vector83.h"
static __attribute__((noinline,hot,used,section("rpc_dispatch"))) uint64_t rpc_native(unsigned cycle)
{
    unsigned native_base=cycle, lastpc=0, last=0;
#ifdef RPC_DISPATCH89
    unsigned restart89=0;
#endif
#ifdef RPC_TAIL84
    unsigned follow84=0;
#endif
#ifdef RPC_VECTOR83
restart83: ; // bank, privilege, R15 mask, bias and lookup key are all live
#endif
    unsigned psr_bit=cpsr==15, suffix=rpc_tag(0);
    // RPCEmu permits MRC into R15 to change its low bits without a
    // bank change. Keep that unusual 26-bit state in the interpreter.
    // A native chain cannot change either the bank or these bits.
    if (__builtin_expect(psr_bit && (arm.reg[15]&3u)!=arm.mode,0)) return cycle;
    // Masked IRQs may now stay linked. The carry-sensitive 26-bit page
    // has no native entry, regardless of earlier unmasked execution.
    unsigned masked26=psr_bit && arm.event;
    uint32_t mask=arm.r15_mask, pc=PC;
    // r4's low two bits never change in a native chain.
    // Fold their removal, the pipeline offset and the two tag bits into
    // one subtraction. Truncate afterwards, including for a PC wrap.
    unsigned bias=8+(arm.reg[15]&3)-(2|psr_bit);
    // Bit 1 distinguishes a valid entry even for a 32-bit fetch at VA 0.
#ifdef RPC_HOT80
    if (__builtin_expect(!--j_countdown80,0)) j_refresh80();
#endif
    struct j_block *b;
#ifdef RPC_DISPATCH89
    if (restart89) b=j_restart89(pc|2|psr_bit,pc,restart89-1);
    else
#endif
    b=j_entry85(pc|2|psr_bit,pc);
    for (;;) {
        unsigned n=b->count;
        if (!n && --b->heat) { ++rpc_batch.cold; break; }
        struct mapping *m=mappings[0]+b->fetch;
        if (m->tag!=((pc&~1023u)|suffix)) {
            ++rpc_batch.fetch_misses;
            if (!n) b->heat=1;
            break;
        }
        const uint32_t *src=m->base+((pc>>2)&255);
        unsigned slot=b-j_cache;
        if (!n) {
            j_compile(b,slot,pc,src);
            n=b->count;
            if (!n) break;
        }
        unsigned budget=rpc_batch.boundary-cycle,entry=b->cell;
        if (n>budget) {
            struct j_parts p=j_table.short_form[slot];
            unsigned choice=(uint16_t)p.large<=budget ? p.large : p.small;
            if ((uint16_t)choice>budget) {
                if (__builtin_expect(rpc_probe.active,0)) {
                    ++rpc_probe.dispatch_short;
                    rpc_probe.dispatch_sum+=budget;
                }
                break;
            }
            entry=choice>>16;
        }
        if (!j_valid(b,slot,m->base,src,n)) {
            rpc_unlink(j_watch+slot);
            b->heat=J_HEAT; b->count=0;
            ++rpc_batch.modified;
            break;
        }
        uint64_t result;
#ifdef RPC_HOT80
        if (__builtin_expect(j_countdown80==1 && budget<=200,0)) {
#ifdef RPC_DISPATCH86
            // The same sparse sample as trace training. Only a
            // validated start is included, never a speculative key.
            ++rpc_batch.sample86;
            rpc_batch.first86+=!(slot&(J_WAYS-1));
#endif
            result=j_record80(arm.reg,m->base,mappings[1],m->tag,
                             b,(entry<<16)|budget,j_pool,
                             (uintptr_t)j_snapshot-6u*(uintptr_t)j_cache,mask|3,bias,j_cache,j_edges80);
            j_learn80((result>>40)&255,mask);
        } else
#endif
        result=j_chain(arm.reg,m->base,mappings[1],m->tag,
                                b,(entry<<16)|budget,j_pool,
                                (uintptr_t)j_snapshot-6u*(uintptr_t)j_cache,mask|3,bias,j_cache);
        unsigned state=(unsigned)(result>>32), ret=state>>16;
        unsigned done=budget-(state&255), prefix=ret&63, hops=(state>>8)&255;
#ifdef RPC_V81
        if (__builtin_expect(rpc_exitmask81,0)) {
#ifdef RPC_TAIL84
            if (follow84) {
                ++rpc_batch.tail84.fit;
                rpc_batch.tail84.continued+=done!=0;
                rpc_batch.tail84.words+=done;
            }
#endif
#ifdef RPC_V83
            rpc_record83(ret,done,(arm.reg[15]-8)&mask,state&255u);
#else
            rpc_record81(ret,done,(arm.reg[15]-8)&mask);
#endif
        }
#ifdef RPC_TAIL84
        follow84=0;
#endif
#endif
#if defined(RPC_V83) && !defined(RPC_NO_FOUR83)
        // A completed short copy spans at least four guest words.
        // The returned descriptor is its exact owner even on zero hops.
        // Skip the generic rollback and all guard/handler classification.
        if (ret&1024) {
            const struct j_block *owner=(const struct j_block *)(uintptr_t)(unsigned)result;
            unsigned index=prefix-1;
            uint32_t site=owner->other&J_TRACE ? j_snapshot[owner-j_cache][index]
                                               : (owner->key&~3u)+index*4;
            const struct mapping *fetch=mappings[0]+owner->fetch;
            if (pccache!=(site>>10) && fetch->tag==rpc_tag(site)) {
                pccache2=fetch->base;
                pccache=site>>10;
            }
            rpc_batch.links+=hops;
            rpc_batch.chains+=hops;
            ++rpc_batch.partial;
            rpc_batch.partial_steps+=prefix;
            cycle+=done;
#ifdef RPC_TAIL84
            // Keep the exact retirement site even if a cold lookup or
            // publication recycles the prefix owner. Do not write a link
            // into it: its full-length successor may be quite different.
            // A joined branch may refund skipped words, but a completed
            // prefix always made progress.
            // The common entry repeats the permission, budget, backing
            // and complete code checks, including on an alias rewrite.
            if ((state&255)>=4 && !arm.event) {
                uint32_t tail=(arm.reg[15]-8)&mask;
                if ((tail^site)<1024 && fetch->tag==rpc_tag(tail) &&
                    owner->trusted==fetch->base && !rpc_batch.trace) {
                    lastpc=site;
                    last=fetch->base[(site>>2)&255];
                    pc=tail;
                    b=j_entry85(pc|2|psr_bit,pc);
                    follow84=1;
                    continue;
                }
            }
#endif
            rpc_instruction(site,fetch->base[(site>>2)&255],cycle-1);
            rpc_batch.translated+=cycle-native_base;
            return cycle;
        }
#endif
#if defined(RPC_DISPATCH86) || defined(RPC_DISPATCH85)
        // Every ordinary link whose final word exhausted the slice has
        // already removed the speculative hop. Even a zero-hop result
        // identifies the owner. Never commit the target PC as last_pc.
#ifdef RPC_DISPATCH86
        // The rollback at 23 also holds the exact owner and prefix
        // when there IS time left but neither short form fits. Treat
        // both budget exits alike without first classifying other tails.
        if (ret&256) {
#else
        if ((ret&256) && done==budget) {
#endif
            const struct j_block *owner=(const struct j_block *)(uintptr_t)(unsigned)result;
            unsigned index=prefix-1;
            uint32_t site=owner->other&J_TRACE ? j_snapshot[owner-j_cache][index]
                                               : (owner->key&~3u)+index*4;
            rpc_batch.links+=hops;
            rpc_batch.chains+=hops;
            ++rpc_batch.tails;
#ifdef RPC_DISPATCH86
            if (__builtin_expect(rpc_probe.active,0)) {
                unsigned left=state&255;
                ++rpc_probe.remaining[left<2 ? left : 2];
                rpc_probe.chain_sum+=left;
            }
#else
            if (__builtin_expect(rpc_exitmask81!=0,0)) ++rpc_batch.exact85;
            if (__builtin_expect(rpc_probe.active,0)) ++rpc_probe.remaining[0];
#endif
            rpc_instruction(site,mappings[0][owner->fetch].base[(site>>2)&255],cycle+done-1);
            rpc_batch.translated+=cycle+done-native_base;
            return cycle+done;
        }
#endif
        if (hops) {
            rpc_batch.links+=hops;
            rpc_batch.chains+=hops;
            b=(struct j_block *)(uintptr_t)(unsigned)result;
            pc=b->key&~3u;
            n=b->count;
        }
        // Most desktop slices stop at a short form (1024) or a target
        // that no longer fits (256). Both are pure retirement results,
        // never guards, deferred destinations or exception handoffs.
        // Bypass the probes and all direct-operation classifiers, but
        // publish exactly the same final guest PC and live opcode.
        if (ret&(256|1024)) goto ordinary;
        uint32_t tail,opcode;
#ifdef RPC_DISPATCH89
        // Bit 6 is exclusive to a planned decoder tail (192+n).
        // Bypass unrelated guard, store, read and deferred-site tests.
        // As before, only this page's live word can enter the AL
        // classifier. The tail itself need not be part of the snapshot.
        if (ret&64) {
            if (__builtin_expect(rpc_probe.active,0)) j_exit_class(1);
            ++rpc_batch.handoffs;
            if (done>=budget || arm.event) goto ordinary;
            tail=(arm.reg[15]-8)&mask;
            if ((tail^pc)>=1024) goto ordinary;
            opcode=mappings[0][b->fetch].base[(tail>>2)&255];
            goto classify89;
        }
#endif
        if (__builtin_expect(rpc_probe.active && (ret&(128|512)),0))
            j_exit_class(ret&512 ? 2 : !!(ret&64));
        // Classify a sparse sample of unplanned exits. No extra guest
        // fetch or MMIO. The initial desktop profile stays independent.
        if (__builtin_expect((ret&192)==128 && rpc_stream_active &&
                             rpc_batch.guards%1021u==0,0))
            j_exit_class(!done ? 5 : ret&16384 ? 4 : 3);
        // Only single stores with a retired prefix carry this marker.
        // On success revalidate the next PC and body from C, including
        // the complete snapshot when the store patched this very page.
        // The helper never walks tables or touches a device. A pending
        // masked IRQ keeps the existing 100-step device boundaries.
        if (__builtin_expect((ret&16384) && done<budget,0)) {
            uint32_t tail=(arm.reg[15]-8)&mask;
            const struct mapping *fetch=rpc_entry(tail,0);
            if (fetch->tag==rpc_tag(tail)) {
                uint32_t opcode=fetch->base[(tail>>2)&255];
                unsigned cond=opcode>>28;
                if ((cond==14 || (cond<14 && flaglookup[cond][arm.reg[cpsr]>>28])) &&
                    rpc_finish_store(tail,opcode,fetch)) {
                    ++rpc_batch.guards;
                    ++native_base;
                    cycle+=done+1;
                    lastpc=tail;
                    last=opcode;
                    arm.reg[15]+=4;
                    goto successor;
                }
            }
        }
        // The rejected LDR has no side effects. The full scalar decoder
        // is about to re-fetch it and publish its PC before any MMIO.
        // Avoid a redundant decoded-cache visit and a second grant miss.
        if ((ret&2048) && done<budget && !arm.event) {
            ++rpc_batch.guards;
            ++rpc_batch.direct_loads;
            cycle+=done;
            rpc_batch.translated+=cycle-native_base;
            return cycle | ((uint64_t)J_SCALAR_READ<<32);
        }
#ifdef RPC_DISPATCH89
        if (ret&(512|4096|8192)) {
            if (ret&512) ++rpc_batch.deferred;
#else
        if (ret&(64|512|4096|8192)) {
            if (ret&64) ++rpc_batch.handoffs;
            else if (ret&512) ++rpc_batch.deferred;
#endif
            // A deferred successor can be on a different page. Its hint
            // supplies no permission. Require a live fetch tag and read
            // the actual word, even on an already linked branch.
            if (done<budget && !arm.event) {
                tail=(arm.reg[15]-8)&mask;
                const struct mapping *fetch;
                if (ret&512) {
                    fetch=rpc_entry(tail,0);
                    if (fetch->tag!=rpc_tag(tail)) goto ordinary;
                } else {
                    // Same grant as the last retired body. No native
                    // instruction can remap it or change privilege.
                    if ((tail^pc)>=1024) goto ordinary;
                    fetch=mappings[0]+b->fetch;
                }
                {
                    opcode=fetch->base[(tail>>2)&255];
                    // Bits 12 and 13 are pre-commit guards after a
                    // nonempty prefix. Verify the live word and predicate
                    // before sending the operation to a direct handler.
                    // LDM^ rechecks its entire grant, including writeback.
                    if (ret&(4096|8192)) {
                        unsigned cond=opcode>>28;
                        if (cond==15 || (cond!=14 &&
                            !flaglookup[cond][arm.reg[cpsr]>>28])) goto ordinary;
                        if (ret&4096) {
                            if (cond==14 || ((opcode>>24)&15)!=15) goto ordinary;
                            ++rpc_batch.conditional_swi;
                        } else {
                            if (!psr_bit ||
                                !(((opcode&0x0ffffff0)==0x01b0f000 && RM!=15) ||
                                  ((opcode&0x0e508000)==0x08508000 && RN!=15 &&
                                   (opcode&0x7fff) && (!(opcode&(1u<<21)) ||
                                   !(opcode&(1u<<RN)))))) goto ordinary;
                            ++rpc_batch.restore_guards;
                        }
                        ++rpc_batch.guards;
                        goto direct;
                    }
#ifdef RPC_DISPATCH89
classify89:
#endif
                    if ((opcode>>24)==0xef ||
                        ((opcode&0xfffffff0)==0xe1b0f000 && RM!=15)) goto direct;
                    if (!psr_bit && done && rpc_control32(opcode)) {
                        if (ret&512) ++rpc_batch.direct_deferred;
                        ++rpc_batch.direct_psr;
                        ++rpc_batch.direct_control;
                        // This C instruction is retired but is not part
                        // of the emitted A32 count. Publish it on any
                        // subsequent miss, including the final slot.
                        ++native_base;
                        cycle+=done+1;
                        lastpc=tail;
                        last=opcode;
                        arm.reg[15]+=4;
                        goto successor;
                    }
                    if (((opcode&0xfe508000)==0xe8508000 && RN!=15 && (opcode&0x7fff)) ||
                        ((opcode>>28)==14 && rpc_psr_tail(opcode))) {
direct:
                        if (ret&512) ++rpc_batch.direct_deferred;
                        cycle+=done;
                        rpc_batch.translated+=cycle-native_base;
#ifdef RPC_VECTOR83
                        if (!rpc_stream_active && done) {
                            unsigned advanced=rpc_bridge83(opcode,cycle);
                            if (advanced) {
                                cycle+=advanced;
                                // Same explicit scalar exit as a failed load.
                                // A new trace must see the very next fetch.
                                if (!rpc_batch.boundary || rpc_batch.trace || arm.event)
                                    return cycle | ((uint64_t)J_SCALAR_READ<<32);
                                if (rpc_batch.boundary-cycle<2) return cycle;
                                native_base=cycle;
#ifdef RPC_DISPATCH89
                                restart89=1+(((opcode>>24)&15)==15);
#endif
                                goto restart83;
                            }
                        }
#endif
                        return cycle | ((uint64_t)opcode<<32);
                    }
                }
            }
        }
ordinary:
        if (done) {
            // A guard at prefix zero leaves the prior branch as last op.
            unsigned index=(prefix ? prefix : n)-1;
            lastpc=b->other&J_TRACE ? j_snapshot[b-j_cache][index] : pc+index*4;
            last=mappings[0][b->fetch].base[(lastpc>>2)&255];
            cycle+=done;
        }
        if (ret&128) {
            if (ret&64) break; // planned exit, no direct handler
            ++rpc_batch.guards;
            rpc_batch.empty_guards+=!done;
            break;
        }
#if !defined(RPC_V83) || defined(RPC_NO_FOUR83)
        if (ret&1024) {
            // This prefix replaces the final scalar fetches. Hand off
            // their actual page and live backing together, even on an
            // exact fit where the decoder never visits its page label.
            // A trace stays inside one grant. Never install a pointer
            // for the next PC, which may have just crossed the page.
            if (pccache!=(lastpc>>10)) {
                const struct mapping *fetch=mappings[0]+b->fetch;
                if (fetch->tag==rpc_tag(lastpc)) {
                    pccache2=fetch->base;
                    pccache=lastpc>>10;
                }
            }
            ++rpc_batch.partial;
            rpc_batch.partial_steps+=prefix;
            break;
        }
#endif
        // Bits 8 and 9 avoid repeating the same successor lookup in C.
        if (ret&512) break;
        if (ret&256) {
            // A fully spent slice is different from a partial tail.
            // Retirements include any refunds from short branch joins.
            if (__builtin_expect(rpc_probe.active,0)) {
                unsigned left=rpc_batch.boundary-cycle;
                ++rpc_probe.remaining[left<2 ? left : 2];
                rpc_probe.chain_sum+=left;
            }
            ++rpc_batch.tails;
            break;
        }
successor:
        if (rpc_batch.boundary-cycle<2) break;
        pc=(arm.reg[15]-8)&mask;
        // Last 1 KiB stays scalar to exclude a mid-block carry into I/F.
        // On carry from an indirect branch retirement, R15's address
        // becomes zero, so the pipelined PC is 03fffff8, also excluded.
        if (masked26 && pc>=0x03fffc00u) break;
        uint32_t key=pc|2|psr_bit;
        struct j_block *next=b+b->link;
        // An evicted or indirect successor is never entered by address.
        // Look up the actual target and repeat all permission checks.
        if (next->key!=key) {
            next=j_entry85(key,pc);
            // A colliding lookup may have just evicted b. Never replace
            // a new cold entry's heat counter with a successor hint.
            if (b->count) {
                b->other=j_secondary(b->link,b->other&J_TRACE);
                b->link=(int16_t)(next-b);
            }
        } else ++rpc_batch.links;
        b=next;
    }
    if (cycle!=native_base) {
        rpc_instruction(lastpc,last,cycle-1);
        rpc_batch.translated += cycle-native_base;
    }
    return cycle;
}
#else
void rpc_reset_translations(void) {}
int rpc_rewatch_destination(uint32_t pc,const uint32_t *base,int enable)
{
    (void)pc; (void)base; (void)enable;
    return 0;
}
#endif
