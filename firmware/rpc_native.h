// SPDX-License-Identifier: GPL-2.0-only
// A32 backend for the MiSTer Cortex-A9. Stateless translations of hot,
// straight-line ARMv4 sequences. The interpreter retains interrupts, timing,
// exceptions, CP15, peripherals and the complete SA-110 instruction set.
//
// j_chain passes r0 = guest reg[], r1 = current executable 1 KiB
// backing page, r2 = read/write grant tables, r3 = current permission
// tag suffix. r4 = guest R15 (includes PSR in 26-bit mode), r5 = guest CPSR.
// All bodies preserve r0-r3, r10 (active block), lr and the upper 24 bits of r11.
// All guest register numbers select bounded offsets, never host registers.
// No guest addresses or words are ever used as host branch targets.
#if defined(__arm__) && !defined(RPC_DISABLE_NATIVE)
#include <sys/mman.h>
#include <unistd.h>
#include <stddef.h>

// Hot tags are separate from the opcode snapshots. A whole four-way
// set fits in 64 bytes on ARM. Successors are replaceable hints only.
// The temporary emitter must also fit a load/store-heavy stereo loop
// including its back edge. Published bodies still pay only for used cells.
enum { J_SETS=4096, J_WAYS=4, J_SLOTS=J_SETS*J_WAYS,
       J_BODY=320, J_MAX=24, J_WORDS=J_BODY+2*J_MAX, J_HEAT=8,
       J_TRACE=0x8000, J_UNIT=128, J_PER_PAGE=4096/J_UNIT, J_PAGES=2048 };
struct j_block {
    uint32_t key;
    const uint32_t *trusted; // exact 1 KiB backing base, NULL for snapshots
    uint16_t link, cell;
    uint8_t count, fetch;
    // Cold blocks do not participate in linking. Once published the same
    // two bytes hold a second validated successor (e.g. taken/not taken).
    // Bit 15 marks a non-linear trace that requires continuous trust.
    union { uint16_t other; uint8_t heat; };
};
static struct j_block j_cache[J_SLOTS] __attribute__((aligned(64)));
// Untrusted linear blocks compare each word. Non-linear, same-page
// traces use this storage for the PC of each logical retired instruction.
// A revoked trace is never compared as a linear snapshot or re-entered.
static uint32_t j_snapshot[J_SLOTS][J_MAX];
static struct rpc_watch j_watch[J_SLOTS];
static uint8_t j_hand[J_SETS];
// Pack neighbouring publications together instead of hashing every small
// block onto a separate 1 KiB stride. A recycled page revokes all *current*
// owners before reuse. An old ownership record cannot evict a newer copy
// on a different page. No page is writable during guest execution.
static uint32_t *j_pool;
static unsigned j_head;
static struct j_page {
    uint16_t slot[J_PER_PAGE];
    unsigned used;
} j_pages[J_PAGES];
_Static_assert(sizeof(struct j_block)==16 && J_SLOTS<=65536, "A32 index layout");
_Static_assert(sizeof(struct mapping)==8 && offsetof(struct mapping,base)==4, "A32 mapping layout");
_Static_assert(sizeof(mappings[0])==2048, "A32 grant table layout");
_Static_assert(J_UNIT % 4==0 && 4096%J_UNIT==0 && J_WORDS*4<=4096 &&
               J_PER_PAGE*J_PAGES<=65536 && RPC_GRANTS<=256, "A32 page layout");

struct j_emit {
    uint32_t code[J_WORDS];
    unsigned at, psr, exits[3*J_MAX], nexit, apsr, forwarded;
    unsigned pending, flags, dirty, owner[10];
    unsigned guard[3*J_MAX], guards, guarded;
    uint32_t path[J_MAX];
    unsigned starts[J_MAX], skips[J_MAX], targets;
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
static inline void j_leave(struct j_emit *e, unsigned cond)
{
    e->exits[e->nexit++] = e->at;
    je(e,(cond<<28)|0x0a000000);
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
static void j_pc(struct j_emit *e)
{
    je(e,0xe2888004); // ADD r8,r8,#4
    je(e,0xe1a08128); // LSR r8,r8,#2
    je(e,0xe7c04118 | ((e->psr==4 ? 25u:31u)<<16)); // BFI r4,r8,#2,#24/30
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
static void j_flags(struct j_emit *e,unsigned nz_only)
{
    // BFI keeps the low 28 (or 30) guest bits, including PC in 26-bit
    // mode. Multiply changes NZ only. No host status bits leak through.
    je(e,0xe10f6000);                                  // MRS r6,APSR
    je(e,(nz_only ? 0xe7dd6010:0xe7db6010) | e->psr); // BFI r6,psr,#0,#30/28
    je(e,0xe1a00006 | (e->psr<<12));                  // MOV psr,r6
    if (!nz_only) e->apsr=1;
}
static inline void j_restore(struct j_emit *e)
{
    // MRS, BFI, non-S arithmetic and loads/stores leave APSR untouched.
    // Reuse a preceding compare for predicates and carry consumers.
    if (!e->apsr) je(e,0xe128f000 | e->psr);
    e->apsr=1;
}
// VA r6, optional writeback r7. All aborts occur before the first side
// effect. Only exact, current, untracked grants permit direct access.
// Store aliases of this block must exit to the live opcode decoder even
// if they came from a completely different virtual address.
static void j_address(struct j_emit *e,unsigned load,unsigned byte,unsigned span,unsigned n)
{
    e->apsr=0;                // the grant check clobbers NZCV
    je(e,0xe1a08526);         // r8 = va >> 10
    je(e,0xe0289826);         // r9 = r8 ^ (va >> 16)
    je(e,0xe20990ff);         // AND r9,r9,#255
    je(e,0xe0829189);         // ADD r9,r2,r9,LSL #3
    if (load) {
        je(e,0xe183c508);     // ORR r12,r3,r8,LSL #10
        je(e,0xe1c980d0);     // LDRD r8,r9,[r9] (tag and base, no writeback)
    } else {
        je(e,0xe599c800);     // LDR r12,[r9,#2048]
        je(e,0xe1838508);     // ORR r8,r3,r8,LSL #10
        je(e,0xe5999804);     // LDR r9,[r9,#2052]
    }
    je(e,0xe158000c);         // CMP r8,r12 (equality only)
    j_guard(e,1,n);           // BNE
    if (!load) {
        je(e,0xe1590001);     // CMP r9,r1
        j_guard(e,0,n);
    }
    if (!span) {
        // One byte/word operation: use a register offset directly in
        // LDR/STR. Keep r6 intact for the SA-110 unaligned load rotation.
        je(e,byte ? 0xe7e98056 : 0xe7e78156); // UBFX r8,r6,#0,#10 or #2,#8
        return;
    }
    if (byte) {
        je(e,0xe7e98056);     // UBFX r8,r6,#0,#10
        je(e,0xe089c008);     // ADD r12,r9,r8
        return;
    }
    je(e,0xe7e78156);         // aligned word index, not byte offset
    if (span>4) {
        je(e,0xe3580000 | (256-span/4)); // last starting word that fits
        j_guard(e,8,n);       // BHI
    }
    je(e,0xe089c108);         // ADD r12,r9,r8,LSL #2
}

// Two unconditional word loads at [Rn] and [Rn,#4] can share a grant
// if the first load preserves Rn. Reject both before any side effects
// at a subpage boundary. Replicate ARMv4's rotation on *each* word.
static int j_word_pair(struct j_emit *e,uint32_t opcode,uint32_t next,unsigned n)
{
    unsigned second=(next>>12)&15;
    // STR Ra,[Rn],#4 followed by STR Rb,[Rn],#4 (stereo output).
    // Exclude register overlap with writeback and all PC operands.
    // The full 8-byte grant and code alias check precede both stores.
    if ((opcode&0xfff00fff)==0xe4800004 &&
        (next&0xffff0fff)==(opcode&0xffff0fff) &&
        RN!=15 && RD!=15 && second!=15 && RN!=RD && RN!=second) {
        j_load(e,6,RN);
        j_address(e,0,0,8,n);
        j_load(e,7,RD);
        j_load(e,8,second);
        je(e,0xe88c0180); // STMIA r12,{r7,r8}
        je(e,0xe2866008); // ADD r6,r6,#8, preserve low bits for writeback
        j_store(e,RN,6);
        je(e,0xe2844008);
        e->forwarded=second+1;
        return 1;
    }
    if ((opcode&0xfff00fff)!=0xe5900000 ||
        (next&0xffff0fff)!=((opcode&0xffff0000)|4) ||
        RD==RN || RN==15 || RD==15 || second==15) return 0;
    j_load(e,6,RN);
    j_address(e,1,0,8,n);
    je(e,0xe89c0180); // LDMIA r12,{r7,r8}
    je(e,0xe1a06186); // LSL r6,r6,#3
    je(e,0xe1a07677); // ROR r7,r7,r6
    je(e,0xe1a08678); // ROR r8,r8,r6
    j_store(e,RD,7);
    j_store(e,second,8);
    je(e,0xe2844008); // retire both
    e->forwarded=second+1;
    return 1;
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
    if (e->flags) {
        // If the predicate failed, APSR still holds the incoming flags.
        je(e,0xe10fc000);              // MRS r12,APSR
        je(e,0xe7dbc010 | e->psr);     // BFI r12,psr,#0,#28
        je(e,0xe1a0000c | (e->psr<<12));
        e->flags=0;
    }
    if (!replace_pc) je(e,0xe2844000 | e->pending); // one ADD for the whole run
    e->forwarded=e->owner[8];
    memset(e->owner,0,sizeof e->owner);
    e->pending=0;
}
static int j_alu(struct j_emit *e,uint32_t opcode,unsigned n)
{
    // The usual subroutine return does not need a register allocation
    // followed by a MOV to r8. Keep both +4 steps, including the precise
    // order of 26-bit wrapping relative to PSR insertion.
    if ((opcode&0x0ffffff0)==0x01a0f000 && RM!=15 && (opcode>>28)!=15) {
        unsigned cond=opcode>>28, skip=0;
        if (cond!=14) {
            j_restore(e);
            skip=e->at;
            je(e,((cond^1)<<28)|0x0a000000);
        }
        if (e->forwarded!=RM+1) j_load(e,8,RM);
        j_pc(e);
        if (cond!=14) {
            // Return on the taken path. A failed predicate leaves r8
            // and APSR untouched, so the fall-through can stay native.
            je(e,0xe2844004);
            je(e,0xe3a0c000 | (n+1));
            j_leave(e,14);
            j_patch(e,skip);
        }
        je(e,0xe2844004);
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
    j_pc(e);
    if (cond!=14) j_patch(e,skip);
    return 1;
}

// Return -1 to leave the instruction to the interpreter, 0 to continue,
// 1 to end a basic block. The encoder emits only fixed instruction forms.
static int j_one(struct j_emit *e,uint32_t opcode,unsigned n,uint32_t pc)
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
    if (!group && (opcode&0x0fc000f0)==0x90) {
        // MUL(S), MLA(S). Leave unpredictable overlaps to RPCEmu.
        if (MULRD==15 || MULRM==15 || MULRS==15 || MULRD==MULRM ||
            (update && MULRN==15)) return -1;
        j_load(e,6,MULRM);
        j_load(e,7,MULRS);
        if (update) j_load(e,9,MULRN);
        je(e,(update ? 0xe0289796:0xe0080796) | (s<<20)); // MLA/MUL r8,r6,r7[,r9]
        if (s) j_flags(e,1);
        j_store(e,MULRD,8);
    } else if (j_signed_half(opcode)) {
        if (RN==15 || RM==15 || RD==15) return -1;
        if (prior!=RN) j_load(e,6,RN);
        if (prior!=RM) j_load(e,7,RM);
        je(e,(up ? 0xe0806000:0xe0406000) |
             ((prior==RN ? 8:6)<<16) | (prior==RM ? 8:7));
        // arm_ldrsh reads a word and selects the half by address bit 1.
        // Dropping bit 0 matches odd guest addresses too, and ensures
        // that the halfword never crosses the 1 KiB grant boundary.
        je(e,0xe3c66001); // BIC r6,r6,#1
        j_address(e,1,1,2,n);
        je(e,0xe1dc80f0); // LDRSH r8,[r12]
        j_store(e,RD,8);
        if (cond==14) e->forwarded=RD+1;
    } else if (group==2 && RN==15 && pre && !update && s && (!byte || RD!=15)) {
        // PC-relative literals have a fixed virtual address for this
        // block key. Fold the hash and offset only. The live read grant
        // (distinct from fetch), privilege and actual bytes can change.
        uint32_t va=(pc+8)&(e->psr==4 ? 0x03fffffcu : 0xfffffffcu);
        va+=up ? opcode&4095u : 0u-(opcode&4095u);
        unsigned off=(rpc_entry(va,1)-mappings[1])*sizeof(struct mapping);
        je(e,0xe592c000 | off);     // LDR r12,[r2,#tag]
        je(e,0xe5929004 | off);     // LDR r9,[r2,#base]
        j_li(e,8,va&~1023u);
        je(e,0xe1838008);          // ORR r8,r3,r8
        je(e,0xe158000c);          // CMP r8,r12
        e->apsr=0;
        j_guard(e,1,n);
        if (byte) je(e,0xe5d98000 | (va&1023));
        else {
            je(e,0xe5998000 | (va&1020));
            if (va&3) je(e,0xe1a08068 | ((va&3)<<10)); // ROR r8,r8,#8/16/24
        }
        if (RD==15) { j_pc(e); end=1; }
        else {
            j_store(e,RD,8);
            if (cond==14) e->forwarded=RD+1;
        }
    } else if (group==2 || group==3) {
        unsigned wb=!pre || update;
        if ((RN==15 && wb) || (RD==15 && (!s || byte)) ||
            (!pre && update) || (s && RD==RN && wb)) return -1;
        if (group==3 && ((opcode&16) || RM==15)) return -1;
        if (prior==RN) je(e,0xe1a06008); // MOV r6,r8
        else j_base(e,RN);
        // Pre-indexed, no writeback: compute the address directly in r6.
        unsigned dest=wb ? 7 : 6;
        if (group==2 && (opcode&4095)<256) {
            if (wb || (opcode&255))
                je(e,(up ? 0xe2860000:0xe2460000) | (dest<<12) | (opcode&255));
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
        j_address(e,s,byte,0,n);
        if (s) {
            je(e,byte ? 0xe7d98008 : 0xe7998108); // LDR[B] r8,[r9,r8{,LSL #2}]
            if (!byte && !(RN==15 && group==2 && !(opcode&3))) {
                je(e,0xe1a06186); // LSL r6,r6,#3
                je(e,0xe1a08678); // ROR r8,r8,r6
            }
            if (RD==15) { j_pc(e); end=1; }
            else {
                j_store(e,RD,8);
                if (cond==14) e->forwarded=RD+1;
            }
        } else {
            j_load(e,12,RD);
            je(e,byte ? 0xe7c9c008 : 0xe789c108); // STR[B] r12,[r9,r8{,LSL #2}]
        }
        if (wb) j_store(e,RN,7);
    } else if (group==4) {
        unsigned list=opcode&65535, span=4*__builtin_popcount(list);
        if (byte || RN==15 || !(list&0x7fff) || (!s && (list&0x8000)) ||
            (update && (list&(1u<<RN)))) return -1;
        j_load(e,6,RN);
        je(e,(up ? 0xe2867000 : 0xe2467000) | span);
        if (!up) je(e,0xe1a06007);
        if (pre==up) je(e,0xe2866004);
        j_address(e,s,0,span,n);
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
        unsigned off=0;
        while (list) {
            unsigned reg=__builtin_ctz(list);
            list &= list-1;
            if (s) {
                je(e,0xe59c8000 | off);
                if (reg==15) { j_pc(e); end=1; }
                else j_store(e,reg,8);
            } else {
                j_load(e,8,reg);
                je(e,0xe58c8000 | off);
            }
            off+=4;
        }
        if (update) j_store(e,RN,7);
    } else if (group==5) {
        if (pre) { je(e,0xe2448004); j_store(e,14,8); }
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
            je(e,0xe3a0c000 | (n+1));
            j_leave(e,14);
        } else end=1;
        if (cond==14 && folded) return end;
    } else return -1;
    if (cond!=14) {
        // A conditional LDR/LDM into PC can fall through on a failed
        // predicate just like a conditional MOV pc,Rm. Keep loop exits
        // separate because their budget check changes host flags.
        if (end && group>=2 && group<=4) {
            je(e,0xe2844004);
            je(e,0xe3a0c000 | (n+1));
            j_leave(e,14);
            end=0;
        }
        j_patch(e,skip);
    }
    je(e,0xe2844004); // advance pipelined guest PC
    return end;
}

static __attribute__((noinline,cold)) void j_compile(struct j_block *block,
        unsigned slot,uint32_t pc,const uint32_t *src)
{
    struct j_emit e={.psr=cpsr==15?4:5};
    const uint32_t *base=src-((pc>>2)&255);
    unsigned rom=rpc_rom_base && (uintptr_t)src-(uintptr_t)rpc_rom_base<rpc_rom_bytes;
    unsigned trace=0, n=0;
    uint32_t cursor=pc, link=0;
    // At most 64 words per operation (including a 16-register transfer).
    // Stay entirely within the current subpage or return to the decoder.
    while (n<J_MAX && (pc^cursor)<1024 && e.at<=J_BODY-80) {
        unsigned offset=(cursor>>2)&255;
        uint32_t opcode=base[offset];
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
        if (!alu || RD==15 || RN==15 || (!group && RM==15) ||
            (e.targets&(1u<<n)) || offset>=254) {
            // An unconditional MOV pc,Rm replaces the entire address
            // before any exit. At the top of the grant an increment
            // could carry into the 26-bit status and must still run.
            unsigned replace=offset<254 && (opcode&0xfffffff0)==0xe1a0f000 && RM!=15;
            j_commit(&e,replace);
        }
        unsigned at=e.at;
        e.path[n]=cursor;
        e.starts[n]=at;
        // A join can have several incoming flag states. A carry from
        // pipelined PC advancement may also reach NZCV at a 26-bit wrap.
        if (e.targets&(1u<<n)) e.forwarded=e.apsr=0;
        if (offset>=254) e.apsr=0;
        // Never elide the entry point of a possible forward branch.
        if (n+1<J_MAX && offset<255 && !(e.targets&(1u<<(n+1))) &&
            j_word_pair(&e,opcode,base[offset+1],n)) {
            if (((base[offset+1]>>12)&15)==14) link=0;
            e.path[n+1]=cursor+4;
            n+=2;
            cursor+=8;
            continue;
        }
        // SWIs, coprocessor operations and PSR returns must still enter
        // the full decoder on the taken path. A failed predicate retires
        // without changing anything except PC. The prefix is committed
        // above, including the flags needed to evaluate this predicate.
        unsigned cond=opcode>>28;
        if (cond<14 && (group>=6 || (group==4 && (opcode&(1u<<22))) ||
                        (alu && RD==15 && (opcode&(1u<<20))))) {
            j_restore(&e);
            j_guard(&e,cond,n);
            je(&e,0xe2844004);
            ++n;
            cursor+=4;
            continue;
        }
        int result=alu ? j_alu(&e,opcode,n) : j_one(&e,opcode,n,cursor);
        if (result<0) { e.at=at; break; }
        ++n;
        if (!result) { cursor+=4; continue; }
        // An unconditional B or BL can include its successor directly.
        // No new mapping, privilege or code-page check is needed inside
        // this grant. Do not follow a cycle, a revoked trace or a target
        // that might mutate while the block is live.
        if ((opcode>>25)!=0x75 || n>=J_MAX || (block->other&J_TRACE)) break;
        cursor+=8+((int32_t)(opcode<<8)>>6);
        if ((pc^cursor)>=1024) break;
        unsigned i=0;
        while (i<n && e.path[i]!=cursor) ++i;
        if (i<n) break;
        if (!trace && !rom) {
            block->trusted=NULL;
            rpc_watch_code(j_watch+slot,base,&block->trusted);
            if (!block->trusted) break;
        }
        trace=1;
    }
    // Do not rebuild a one-word prefix on every visit. Retry eventually
    // because a writable code page can change without changing the VA.
    // Single-word branch veneers and MOV pc,Rm returns can link two hot
    // neighbours. Do not spend a cache entry on an arbitrary prefix.
    if (!n || (n==1 && ((src[0]>>25)&7)!=5 &&
               (src[0]&0xfffffff0)!=0xe1a0f000)) { block->heat=128; return; }
    j_commit(&e,0);
    je(&e,0xe3a0c000 | n);
    for (unsigned i=0;i<e.nexit;i++) j_patch(&e,e.exits[i]);
    je(&e,0xe12fff1e); // BX lr, return to the dispatch loop
    for (unsigned i=0;i<e.guards;) {
        unsigned prefix=e.guard[i]>>16;
        do j_patch(&e,e.guard[i++]&65535);
        while (i<e.guards && (e.guard[i]>>16)==prefix);
        je(&e,0xe3a0c080 | prefix); // MOV r12,#guard + prefix
        je(&e,0xe12fff1e);         // BX lr
    }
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
    const unsigned units=(e.at*4+J_UNIT-1)/J_UNIT;
    if (!j_pool) {
        if (sysconf(_SC_PAGESIZE)!=4096) goto unavailable;
        j_pool=mmap(NULL,J_PAGES*4096u,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
        if (j_pool==MAP_FAILED) { j_pool=NULL; goto unavailable; }
    }
    if ((j_head%J_PER_PAGE)+units>J_PER_PAGE)
        j_head+=J_PER_PAGE-(j_head%J_PER_PAGE);
    j_head%=J_PER_PAGE*J_PAGES;
    unsigned index=j_head/J_PER_PAGE;
    struct j_page *owners=&j_pages[index];
    if (!(j_head%J_PER_PAGE)) {
        for (unsigned i=0;i<owners->used;i++) {
            struct j_block *old=j_cache+owners->slot[i];
            if (old->count && old->cell/J_PER_PAGE==index) {
                rpc_unlink(&j_watch[old-j_cache]);
                old->count=0;
                old->heat=J_HEAT;
                ++rpc_batch.evictions;
            }
        }
        owners->used=0;
    }
    uint32_t *dst=j_pool + j_head*(J_UNIT/4);
    void *page=j_pool + index*(4096/4);
    if (mprotect(page,4096,PROT_READ|PROT_WRITE)) goto unavailable;
    memcpy(dst,e.code,e.at*4);
    if (mprotect(page,4096,PROT_READ|PROT_EXEC)) goto unavailable;
    __builtin___clear_cache((char *)dst,(char *)(dst+e.at));
    // All unsealed code gets a snapshot. Watched RAM may skip the
    // byte comparison only until its first store. Never omit the exact
    // fetch permission and backing page check (including on remap).
    if (rom) block->trusted=base;
    if (trace) memcpy(j_snapshot[slot],e.path,n*4);
    else if (!rom) {
        block->trusted=NULL;
        memcpy(j_snapshot[slot],src,n*4);
        rpc_watch_code(j_watch+slot,base,&block->trusted);
    }
    owners->slot[owners->used++]=(uint16_t)slot;
    block->cell=(uint16_t)j_head;
    block->other=block->link | (trace ? J_TRACE : 0);
    j_head+=units;
    block->count=n;
    ++rpc_batch.blocks;
    return;
unavailable:
    rpc_unlink(j_watch+slot);
    rpc_batch.no_native=1;
    fputs("Native code storage unavailable, continuing with decoded instructions.\n",stderr);
}

// One AAPCS frame covers a whole run of linked native bodies. r0-r5 are
// live across a hit. r11 packs the current slot, number of links traversed
// and remaining instruction budget (16/8/8 bits respectively). A body can
// consume at most 200 guest instructions, including its in-block back edges.
// r12 returns the retired prefix and the guard-exit flag. No C calls here.
// No MMIO, mapping changes, permission changes or writes to the executing
// physical page can retire in a native body. Validate the entire target,
// grant and backing data before every indirect transfer, even on a hit.
// The sole executable address is a bounded *host* cell in the published
// code pool. On two hint misses, check the exact four-way set in place.
// An absent, cold or revoked destination still returns to C.
_Static_assert(offsetof(struct j_block,trusted)==4 &&
               offsetof(struct j_block,link)==8 && offsetof(struct j_block,cell)==10 &&
               offsetof(struct j_block,count)==12 && offsetof(struct j_block,fetch)==13 &&
               offsetof(struct j_block,other)==14 &&
               J_UNIT==128 && J_MAX==24 && J_SETS==4096 && J_WAYS==4 &&
               J_TRACE==0x8000 && J_PAGES<=2048,
               "A32 linked block layout");

static __attribute__((naked,noipa)) uint64_t j_chain(
    uint32_t *regs, const uint32_t *fetch, struct mapping *rw, unsigned tag,
    unsigned state, struct j_block *cache, const uint32_t *pool,
    const uint32_t *snapshot, unsigned keymask, unsigned bias)
{
    __asm__ volatile(
        "push {r4-r11,lr}\n"
        "sub sp,sp,#12\n"           // 48-byte frame, AAPCS alignment
        "ldr r11,[sp,#48]\n"        // slot and budget from C
        "ldr r4,[r0,#60]\n"
        "ldr r5,[r0,#64]\n"
        "mov r6,r11,lsr #16\n"
        "sub r8,r11,#256\n"         // sentinel for prefix-zero guard on entry
        "mov r7,#0\n"
        "str r8,[sp]\n"
        "str r7,[sp,#4]\n"
        "ldr r8,[sp,#52]\n"
        "add r9,r8,r6,lsl #4\n"
        "ldrh r12,[r9,#10]\n"
        "ldr r10,[sp,#56]\n"
        "b 1f\n"
        "4:\n"
        "add r11,r11,#256\n"
        "bfi r11,r6,#16,#16\n"
        "1:\n"                     // validated tag, backing and budget
        "add r8,r10,r12,lsl #7\n"
        "mov r10,r9\n"             // preserve descriptor across BLX
        "blx r8\n"
        "cmp r12,#128\n"
        "bhs 6f\n"
        "ldrh r6,[r10,#8]\n"        // successor hint, independent of PC
        "ldrd r8,r9,[sp,#64]\n"     // address mask and precomputed bias
        "ldr lr,[sp,#52]\n"
        "sub r11,r11,r12\n"
        "sub r7,r4,r9\n"
        "add r9,lr,r6,lsl #4\n"
        "and r7,r7,r8\n"
        // Save the completed predecessor once. Its prefix is needed only
        // on exit or a prefix-zero guard, freeing r12 for the page test.
        "stm sp,{r11,r12}\n"
        "ldr r12,[r10]\n"           // previous key, already granted
        "ldmia r9,{r8,lr}\n"        // successor key and trusted backing
        "eor r12,r12,r7\n"
        "cmp r8,r7\n"
        "bne 5f\n"
        "9:\n"                     // both hints and set matches
        // Within a chain the CPU cannot change permissions or a mapping.
        // On the same VA page r1 is the exact current fetch grant. On
        // other pages verify the full tag before using the backing.
        "cmp r12,#1024\n"
        "blo 16f\n"
        "ldrb r10,[r9,#13]\n"
        "sub r1,r2,#2048\n"         // fetch table precedes read grants
        "bfi r8,r3,#0,#10\n"        // replace page offset with permission tag
        "add r1,r1,r10,lsl #3\n"
        "ldr r10,[r1]\n"
        "ldr r1,[r1,#4]\n"
        "cmp r8,r10\n"
        "bne 8f\n"
        "16:\n"
        "cmp lr,r1\n"
        "bne 2f\n"
        "11:\n"
        "ldrb r8,[r9,#12]\n"
        "ldrh r12,[r9,#10]\n"
        "uxtb lr,r11\n"
        "ldr r10,[sp,#56]\n"
        "cmp r8,#1\n"               // zero on eviction
        "cmphs lr,r8\n"
        "bhs 4b\n"
        "b 8f\n"
        "5:\n"                     // second successor uses identical checks
        "ldrh r6,[r10,#14]\n"
        "ldr r8,[sp,#52]\n"
        "bic r6,r6,#0x8000\n"
        "add r9,r8,r6,lsl #4\n"
        "ldmia r9,{r8,lr}\n"
        "cmp r7,r8\n"
        "beq 9b\n"
        // A shared return or dispatch table often has more than two
        // targets. Reuse j_lookup's four-way hash without leaving this
        // frame. Bits 0 and 1 of the key do not enter the hash. An IRQ
        // with a masked 26-bit PC must still resume through the C path.
        "tst r7,#2\n"
        "beq 8f\n"
        "mov r6,r7,lsr #2\n"
        "eor r6,r6,r7,lsr #13\n"
        "ldr r9,[sp,#52]\n"
        "eor r6,r6,r7,lsr #21\n"
        "ubfx r6,r6,#0,#12\n"
        "add r9,r9,r6,lsl #6\n"
        "ldr r8,[r9]\n"
        "cmp r7,r8\n"
        "beq 13f\n"
        ".rept 2\n"
        "ldr r8,[r9,#16]!\n"
        "cmp r7,r8\n"
        "beq 13f\n"
        ".endr\n"
        "ldr r8,[r9,#16]!\n"
        "cmp r7,r8\n"
        "bne 8f\n"
        "13:\n"
        // Rotate the predecessor's hints exactly as the C lookup would,
        // preserving the trace bit. Both hints are host cache indices.
        // Rejoin before count, budget, grant and backing validation.
        "ldr r6,[sp,#52]\n"
        "ldrh r8,[r10,#14]\n"
        "ldrh lr,[r10,#8]\n"
        "sub r6,r9,r6\n"
        "bfi r8,lr,#0,#15\n"
        "mov r6,r6,lsr #4\n"
        "strh r8,[r10,#14]\n"
        "strh r6,[r10,#8]\n"
        "ldr lr,[r9,#4]\n"
        "mov r8,r7\n"               // restore key after rotating hints
        "b 9b\n"
        "2:\n"
        "cmp lr,#0\n"              // nonzero mismatch = remapped page
        "bne 8f\n"
        // Snapshot comparison reads the candidate words. Check count and
        // remaining budget first, including entries revoked on eviction.
        "ldrb r8,[r9,#12]\n"
        "uxtb lr,r11\n"
        "cmp r8,#1\n"
        "cmphs lr,r8\n"
        "blo 8f\n"
        "ldrh r10,[r9,#14]\n"
        "tst r10,#0x8000\n"        // revoked trace, no linear snapshot
        "bne 8f\n"
        "ubfx r7,r7,#2,#8\n"
        "add lr,r1,r7,lsl #2\n"     // mutable page: check all n words
        "ldr r10,[sp,#60]\n"
        "add r7,r6,r6,lsl #1\n"
        "str r6,[sp,#8]\n"
        "add r10,r10,r7,lsl #5\n"  // snapshot + slot * 96
        "cmp r8,#1\n"
        "beq 12f\n"                // never read past a single branch veneer
        "3:\n"                     // at least two words, word alignment only
        "ldmia lr!,{r6,r7}\n"
        "ldr r9,[r10],#4\n"
        "cmp r6,r9\n"
        "ldr r9,[r10],#4\n"
        "cmpeq r7,r9\n"
        "bne 8f\n"
        "sub r8,r8,#2\n"
        "cmp r8,#2\n"
        "bhs 3b\n"
        "12:\n"
        "cmp r8,#0\n"
        "ldrne r7,[lr]\n"
        "ldrne r9,[r10]\n"
        "cmpne r7,r9\n"
        "bne 8f\n"
        "ldr r6,[sp,#8]\n"
        "ldr r8,[sp,#52]\n"
        "add r9,r8,r6,lsl #4\n"
        "ldrh r12,[r9,#10]\n"
        "ldr r10,[sp,#56]\n"
        "b 4b\n"
        "8:\n"
        "ldr r12,[sp,#4]\n"
        "b 15f\n"
        "6:\n"
        "beq 7f\n"                 // guard after a non-empty prefix
        "add r11,r11,#128\n"
        "sub r11,r11,r12\n"
        "b 15f\n"
        "7:\n"
        "ldr r7,[sp]\n"
        "eor r8,r7,r11\n"
        "tst r8,#255\n"            // unchanged budget: no completed lap
        "ldreq r12,[sp,#4]\n"
        "addeq r11,r7,#256\n"
        "orreq r12,r12,#128\n"
        "15:\n"
        "str r4,[r0,#60]\n"
        "str r5,[r0,#64]\n"
        "mov r0,r11\n"
        "mov r1,r12\n"
        "add sp,sp,#12\n"
        "pop {r4-r11,pc}\n"
    );
}

static inline struct j_block *j_lookup(uint32_t key,uint32_t pc)
{
    unsigned h=((pc>>2) ^ (pc>>13) ^ (pc>>21)) & (J_SETS-1);
    struct j_block *set=j_cache + h*J_WAYS;
    for (unsigned i=0;i<J_WAYS;i++)
        if (set[i].key==key) return set+i;

    // Prefer empty or deferred entries. Give warming entries the same
    // round-robin protection as published ones: otherwise several new
    // targets cycling through a formerly hot set continually replace the
    // same cold way and none ever reaches the translation threshold.
    unsigned victim=j_hand[h];
    for (unsigned i=0;i<J_WAYS;i++) {
        unsigned way=(i+victim)&(J_WAYS-1);
        if (!set[way].count && (!set[way].key || set[way].heat>=J_HEAT)) {
            victim=way;
            break;
        }
    }
    j_hand[h]=(victim+1)&(J_WAYS-1);
    struct j_block *b=set+victim;
    if (b->count) ++rpc_batch.evictions;
    rpc_unlink(j_watch+(b-j_cache));
    *b=(struct j_block){.key=key,.fetch=rpc_entry(pc,0)-mappings[0],.heat=J_HEAT};
    return b;
}

static __attribute__((noinline,hot)) unsigned rpc_native(unsigned cycle)
{
    unsigned start=cycle, lastpc=0, last=0;
    unsigned psr_bit=cpsr==15, suffix=rpc_tag(0);
    // For a pending, masked IRQ in 26-bit mode, check the successor
    // address in C before entering the next block. Link key 1 has bit
    // 1 clear and can never match a valid target (or zero).
    unsigned masked26=psr_bit && arm.event;
    uint32_t mask=arm.r15_mask, pc=PC;
    // r4's low two bits (mode or zero) never change in a native chain.
    // Fold their removal, the pipeline offset and the two tag bits into
    // one subtraction. Truncate afterwards, including for a PC wrap.
    unsigned bias=8+(arm.reg[15]&3)-(masked26 ? 1 : (2|psr_bit));
    // Bit 1 distinguishes a valid entry even for a 32-bit fetch at VA 0.
    struct j_block *b=j_lookup(pc|2|psr_bit,pc);
    for (;;) {
        unsigned n=b->count;
        if (!n && --b->heat) break;
        struct mapping *m=mappings[0]+b->fetch;
        if (m->tag!=((pc&~1023u)|suffix)) {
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
        if (n>rpc_batch.boundary-cycle) break;
        // A remap must reject a trusted ROM or watched RAM backing.
        // After a RAM store, compare every instruction with its snapshot.
        if (b->trusted ? b->trusted!=m->base :
            (b->other&J_TRACE) || memcmp(src,j_snapshot[slot],n*4)!=0) {
            rpc_unlink(j_watch+slot);
            b->heat=J_HEAT; b->count=0;
            ++rpc_batch.modified;
            break;
        }
        unsigned budget=rpc_batch.boundary-cycle;
        uint64_t result=j_chain(arm.reg,m->base,mappings[1],suffix,
                                (slot<<16)|budget,j_cache,j_pool,
                                j_snapshot[0],mask|3,bias);
        unsigned state=(unsigned)result, ret=(unsigned)(result>>32);
        unsigned done=budget-(state&255), prefix=ret&127, hops=(state>>8)&255;
        if (hops) {
            rpc_batch.links+=hops;
            rpc_batch.chains+=hops;
            b=j_cache+(state>>16);
            pc=b->key&~3u;
            src=mappings[0][b->fetch].base+((pc>>2)&255);
            n=b->count;
        }
        if (done) {
            // A guard at prefix zero leaves the prior branch as last op.
            unsigned index=(prefix ? prefix : n)-1;
            if (b->other&J_TRACE) {
                lastpc=j_snapshot[b-j_cache][index];
                last=mappings[0][b->fetch].base[(lastpc>>2)&255];
            } else {
                lastpc=pc+index*4;
                last=src[index];
            }
            cycle+=done;
        }
        if (ret&128) { ++rpc_batch.guards; break; }
        if (rpc_batch.boundary-cycle<2) break;
        pc=(arm.reg[15]-8)&mask;
        // Last 1 KiB stays scalar to exclude a mid-block carry into I/F.
        // On carry from an indirect branch retirement, R15's address
        // becomes zero, so the pipelined PC is 03fffff8, also excluded.
        if (masked26 && pc>=0x03fffc00u) break;
        uint32_t key=pc|2|psr_bit;
        struct j_block *next=j_cache+b->link;
        // An evicted or indirect successor is never entered by address.
        // Look up the actual target and repeat all permission checks.
        if (next->key!=key) {
            next=j_lookup(key,pc);
            // A colliding lookup may have just evicted b. Never replace
            // a new cold entry's heat counter with a successor hint.
            if (b->count) {
                b->other=(b->other&J_TRACE)|b->link;
                b->link=(uint16_t)(next-j_cache);
            }
        } else ++rpc_batch.links;
        b=next;
    }
    if (cycle!=start) {
        rpc_instruction(lastpc,last,cycle-1);
        rpc_batch.translated += cycle-start;
    }
    return cycle;
}
#endif
