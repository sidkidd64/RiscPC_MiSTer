// SPDX-License-Identifier: GPL-2.0-only
// A32 backend for the MiSTer Cortex-A9. Stateless translations of hot,
// straight-line ARMv4 sequences. The interpreter retains interrupts, timing,
// exceptions, CP15, peripherals and the complete SA-110 instruction set.
//
// j_chain passes r0 = guest reg[], r1 = current executable 1 KiB
// backing page, r2 = read/write grant tables, r3 = current permission
// tag suffix. r4 = guest R15 (includes PSR in 26-bit mode), r5 = guest CPSR.
// All bodies preserve r0-r3, lr and the upper 24 bits of r11.
// All guest register numbers select bounded offsets, never host registers.
// No guest addresses or words are ever used as host branch targets.
#if defined(__arm__) && !defined(RPC_DISABLE_NATIVE)
#include <sys/mman.h>
#include <unistd.h>
#include <stddef.h>

// Hot tags are separate from the opcode snapshots. A whole four-way
// set fits in 64 bytes on ARM. Successors are replaceable hints only.
enum { J_SETS=4096, J_WAYS=4, J_SLOTS=J_SETS*J_WAYS,
       J_WORDS=256, J_MAX=24, J_HEAT=8,
       J_UNIT=128, J_PER_PAGE=4096/J_UNIT, J_PAGES=2048 };
struct j_block {
    uint32_t key;
    const uint32_t *immutable;
    uint16_t link, cell;
    uint8_t count, fetch;
    // Cold blocks do not participate in linking. Once published the same
    // two bytes hold a second validated successor (e.g. taken/not taken).
    union { uint16_t other; uint8_t heat; };
};
static struct j_block j_cache[J_SLOTS] __attribute__((aligned(64)));
static uint32_t j_snapshot[J_SLOTS][J_MAX];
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
    unsigned displ = load ? 0 : 2048;
    e->apsr=0;                // the grant check clobbers NZCV
    je(e,0xe3a0c080 | n);     // guard exit marker + retired prefix
    je(e,0xe1a08526);         // r8 = va >> 10
    je(e,0xe0289826);         // r9 = r8 ^ (va >> 16)
    je(e,0xe20990ff);         // AND r9,r9,#255
    je(e,0xe0829189);         // ADD r9,r2,r9,LSL #3
    je(e,0xe599a000 | displ); // LDR r10,[r9,#displ]
    je(e,0xe1838508);         // ORR r8,r3,r8,LSL #10
    je(e,0xe5999004 | displ); // fetch base alongside tag, use only after match
    je(e,0xe158000a);         // CMP r8,r10
    j_leave(e,1);             // BNE
    if (!load) {
        je(e,0xe1590001);     // CMP r9,r1
        j_leave(e,0);
    }
    je(e,0xe7e98056);         // UBFX r8,r6,#0,#10
    if (!byte) je(e,0xe3c88003);
    if (span>4) {
        je(e,0xe288a000 | (span-4));
        je(e,0xe35a0b01);     // CMP r10,#1024
        j_leave(e,2);         // BHS
    }
    je(e,0xe089a008);         // ADD r10,r9,r8
}

// Return -1 to leave the instruction to the interpreter, 0 to continue,
// 1 to end a basic block. The encoder emits only fixed instruction forms.
static int j_one(struct j_emit *e,uint32_t opcode,unsigned n,uint32_t pc)
{
    unsigned group=(opcode>>25)&7, op=(opcode>>21)&15;
    unsigned s=(opcode>>20)&1, cond=opcode>>28, test=op>=8 && op<=11;
    unsigned pre=(opcode>>24)&1, up=(opcode>>23)&1, byte=(opcode>>22)&1;
    unsigned update=(opcode>>21)&1;
    if (cond==15) return -1;
    // r8 may still hold the previous unconditional result. All writes are
    // committed normally. Avoid a store-to-load dependency at the very
    // next op only, never across a join or over a possible side exit.
    unsigned prior=e->forwarded-1;
    e->forwarded=0;
    // A non-S ALU op can calculate into scratch speculatively. Predicate
    // only its final register store. Memory and PC writes stay guarded.
    unsigned pred=group<=1 && !s && RD!=15 && (group || (opcode&0x90)!=0x90);
    if (cond!=14) j_restore(e);
    unsigned skip=e->at;
    if (cond!=14 && !pred) je(e,((cond^1)<<28)|0x0a000000);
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
    } else if (group<=1) {
        unsigned unary=op==13 || op==15;
        unsigned regshift=!group && (opcode&16), rs=(opcode>>8)&15;
        unsigned rrx=!group && (opcode&0xff0)==0x60;
        unsigned logical=op<2 || op==8 || op==9 || op>=12;
        // No PSR writes, halfword transfers, long multiply or SWP.
        if ((test && !s) || (s && RD==15) ||
            (regshift && ((opcode&128) || rs==15 || RM==15 || RD==15 || RN==15)))
            return -1;
        // A32 can execute all immediate shifts, including RRX, and
        // register shifts (low eight bits, including counts >=32).
        // Predicated ops already restored C and V above. Arithmetic
        // flag writers ignore incoming flags except ADC/SBC/RSC and RRX.
        if (cond==14 && (rrx || (s && logical) || (op>=5 && op<=7)))
            j_restore(e);
        if (!unary && prior!=RN) j_base(e,RN);
        if (!group && prior!=RM) j_load(e,7,RM);
        if (regshift && prior!=rs) j_load(e,9,rs);
        unsigned operand=group ? (0x02000000 | (opcode&4095)) :
            (regshift ? ((opcode&0x70)|((prior==rs ? 8:9)<<8)) : (opcode&0xfe0))
            | (prior==RM ? 8:7);
        je(e,0xe0000000 | (op<<21) | (s<<20) | (unary?0:(prior==RN ? 8:6)<<16) |
             (test?0:8<<12) | operand);
        if (s) j_flags(e,0);
        if (!test) {
            if (RD==15) { j_pc(e); end=1; }
            else if (pred && cond!=14) je(e,(cond<<28)|0x05808000|(RD*4)); // STRcc
            else {
                j_store(e,RD,8); // flag writer already guarded by Bcc
                if (cond==14) e->forwarded=RD+1;
            }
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
        j_address(e,s,byte,4,n);
        if (s) {
            je(e,byte ? 0xe5da8000 : 0xe59a8000);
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
            j_load(e,8,RD);
            je(e,byte ? 0xe5ca8000 : 0xe58a8000);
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
            if (s) {
                je(e,0xe8ba0300); // LDMIA r10!,{r8,r9}
                j_store(e,a,8);
                j_store(e,b,9);
            } else {
                j_load(e,8,a);
                j_load(e,9,b);
                je(e,0xe8aa0300); // STMIA r10!,{r8,r9}
            }
        }
        unsigned off=0;
        while (list) {
            unsigned reg=__builtin_ctz(list);
            list &= list-1;
            if (s) {
                je(e,0xe59a8000 | off);
                if (reg==15) { j_pc(e); end=1; }
                else j_store(e,reg,8);
            } else {
                j_load(e,8,reg);
                je(e,0xe58a8000 | off);
            }
            off+=4;
        }
        if (update) j_store(e,RN,7);
    } else if (group==5) {
        if (pre) { je(e,0xe2448004); j_store(e,14,8); }
        // Fold the pipelined PC correction into the signed displacement.
        // An 8-bit immediate rotated right 30 encodes +/-255 words.
        int32_t delta=((int32_t)(opcode<<8)>>6)+4;
        unsigned words=(unsigned)(delta<0 ? -delta : delta)>>2;
        // A known displacement within a 64 MiB segment leaves all the
        // embedded PSR bits alone. Only wrapping 26-bit branches need BFI.
        unsigned wrap=e->psr==4 && ((pc+8)^(pc+8+delta))>>26;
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
        if (!pre && n && delta==-(int32_t)(4*n+4)) {
            je(e,0xe6efc07b);              // UXTB r12,r11
            je(e,0xe35c0000 | (2*(n+1))); // CMP r12,#two complete iterations
            je(e,0x224bb000 | (n+1));     // SUBHS r11,r11,#block length
            je(e,0x22844004);             // ADDHS r4,r4,#4 (retire branch)
            je(e,0x2a000000 | ((0u-e->at-2)&0xffffff)); // BHS body
            end=1; // not taken or budget exhausted: retire once below
        } else if (cond!=14 && (n<3 || (!pre && (opcode&0xffffff)<3))) {
            // A short conditional prefix can continue on the fall-through
            // path. A taken branch leaves with the exact retired count.
            je(e,0xe2844004);
            unsigned to=n+2+(opcode&0xffffff);
            if (!pre && (opcode&0xffffff)<3 && to<J_MAX) {
                e->targets|=1u<<to;
                e->skips[n]=e->at;
            }
            je(e,0xe3a0c000 | (n+1));
            j_leave(e,14);
        } else end=1;
    } else return -1;
    if (cond!=14 && !pred) j_patch(e,skip);
    je(e,0xe2844004); // advance pipelined guest PC
    return end;
}

static __attribute__((noinline,cold)) void j_compile(struct j_block *block,
        unsigned slot,uint32_t pc,const uint32_t *src)
{
    struct j_emit e={.psr=cpsr==15?4:5};
    unsigned n=0;
    // At most 64 words per operation (including a 16-register transfer).
    // Stay entirely within the current subpage or return to the decoder.
    while (n<J_MAX && (pc&1023)+4*n<1024 && e.at<=J_WORDS-72) {
        unsigned at=e.at;
        e.starts[n]=at;
        // A join can have several incoming flag states. A carry from
        // pipelined PC advancement may also reach NZCV at a 26-bit wrap.
        if (e.targets&(1u<<n)) e.forwarded=e.apsr=0;
        if (((pc+4*n)&1023)>=1016) e.apsr=0;
        int result=j_one(&e,src[n],n,pc+4*n);
        if (result<0) { e.at=at; break; }
        ++n;
        if (result) break;
    }
    // Do not rebuild a one-word prefix on every visit. Retry eventually
    // because a writable code page can change without changing the VA.
    if (n<2) { block->heat=128; return; }
    je(&e,0xe3a0c000 | n);
    for (unsigned i=0;i<e.nexit;i++) j_patch(&e,e.exits[i]);
    je(&e,0xe12fff1e); // BX lr, return to the dispatch loop
    // A short forward Bcc may rejoin this block if its first target op
    // cannot guard. In that case the last retired PC remains reconstructible
    // even on a later grant failure. Return skipped words to the budget:
    // each block starts with <=200, the total refund is at most J_MAX,
    // and a completed lap always consumes at least one instruction.
    for (unsigned i=0;i<n;++i) {
        unsigned at=e.skips[i];
        if (!at) continue;
        unsigned d=(src[i]&0xffffff)+1, target=i+1+d;
        if (target>=n) continue;
        unsigned group=(src[target]>>25)&7;
        if (group>1 && group!=5) continue;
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
    // Only the explicitly sealed ROM can skip byte comparison. Even
    // there, always check the fetch grant and physical pointer on entry.
    block->immutable = rpc_rom_base && (uintptr_t)src - (uintptr_t)rpc_rom_base < rpc_rom_bytes
                       ? src : NULL;
    if (!block->immutable) memcpy(j_snapshot[slot],src,n*4);
    owners->slot[owners->used++]=(uint16_t)slot;
    block->cell=(uint16_t)j_head;
    block->other=block->link;
    j_head+=units;
    block->count=n;
    ++rpc_batch.blocks;
    return;
unavailable:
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
// code pool. A rejected hint returns to C for the full lookup/decoder.
_Static_assert(offsetof(struct j_block,immutable)==4 &&
               offsetof(struct j_block,link)==8 && offsetof(struct j_block,cell)==10 &&
               offsetof(struct j_block,count)==12 && offsetof(struct j_block,fetch)==13 &&
               offsetof(struct j_block,other)==14 &&
               J_UNIT==128 && J_MAX==24 && J_SLOTS==16384 && J_PAGES<=2048,
               "A32 linked block layout");

static __attribute__((naked,noipa)) uint64_t j_chain(
    uint32_t *regs, const uint32_t *fetch, struct mapping *rw, unsigned tag,
    unsigned state, const struct j_block *cache, const uint32_t *pool,
    const uint32_t *snapshot, unsigned mask, unsigned keybits)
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
        "1:\n"                     // r9 = validated cache entry
        "ldrh r8,[r9,#10]\n"        // published cell
        "ldr r9,[sp,#56]\n"
        "add r8,r9,r8,lsl #7\n"
        "blx r8\n"                 // internal body ABI, BX lr on return
        "cmp r12,#128\n"
        "bhs 6f\n"
        "ldr r8,[sp,#52]\n"
        "mov r7,r11,lsr #16\n"
        "sub r11,r11,r12\n"         // subtract final prefix
        "add r7,r8,r7,lsl #4\n"
        "ldrh r6,[r7,#8]\n"         // hint is a slot index, never a pointer
        "ldr lr,[sp,#64]\n"
        "sub r7,r4,#8\n"
        "add r9,r8,r6,lsl #4\n"
        "ldr r10,[r9]\n"
        "and r7,r7,lr\n"
        "ldr lr,[sp,#68]\n"
        "orr r7,r7,lr\n"            // masked PC | 2 | PSR mode
        "cmp r7,r10\n"
        "bne 5f\n"
        "9:\n"
        "ldrb r8,[r9,#12]\n"        // count is zero on eviction
        "ldrb r10,[r9,#13]\n"
        "uxtb lr,r11\n"
        "cmp r8,#2\n"
        "cmphs lr,r8\n"            // remaining >= count >= 2
        "blo 8f\n"
        "sub r1,r2,#2048\n"         // fetch table precedes read grants
        "add r1,r1,r10,lsl #3\n"
        "mov lr,r7,lsr #10\n"
        "ldr r10,[r1]\n"
        "orr lr,r3,lr,lsl #10\n"
        "ldr r1,[r1,#4]\n"          // target's code page, also store guard
        "cmp lr,r10\n"
        "bne 8f\n"
        "ldr r10,[r9,#4]\n"
        "ubfx r7,r7,#2,#8\n"
        "add lr,r1,r7,lsl #2\n"     // exact live source
        "cmp r10,#0\n"
        "beq 2f\n"
        "cmp r10,lr\n"             // immutable ROM identity
        "bne 8f\n"
        "4:\n"
        "str r11,[sp]\n"            // preserve previous block for a
        "str r12,[sp,#4]\n"         // guard on the next first instruction
        "add r11,r11,#256\n"
        "bfi r11,r6,#16,#16\n"
        "b 1b\n"
        "5:\n"                     // the other arm of a two-way branch
        "mov r10,r11,lsr #16\n"
        "add r10,r8,r10,lsl #4\n"
        "ldrh r6,[r10,#14]\n"
        "add r9,r8,r6,lsl #4\n"
        "ldr r10,[r9]\n"
        "cmp r7,r10\n"
        "beq 9b\n"                 // exactly the same validation for both hints
        "b 8f\n"
        "2:\n"                     // mutable page: verify all n words in pairs
        "ldr r10,[sp,#60]\n"
        "add r7,r6,r6,lsl #1\n"
        "str r6,[sp,#8]\n"
        "add r10,r10,r7,lsl #5\n"  // snapshot + slot * 96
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
        "cmp r8,#0\n"
        "ldrne r7,[lr]\n"
        "ldrne r9,[r10]\n"
        "cmpne r7,r9\n"
        "bne 8f\n"
        "ldr r6,[sp,#8]\n"
        "ldr r8,[sp,#52]\n"
        "add r9,r8,r6,lsl #4\n"
        "b 4b\n"
        "6:\n"
        "beq 7f\n"                 // guard after a non-empty prefix
        "add r11,r11,#128\n"
        "sub r11,r11,r12\n"
        "b 8f\n"
        "7:\n"
        "ldr r7,[sp]\n"
        "eor r8,r7,r11\n"
        "tst r8,#255\n"            // unchanged budget: no completed lap
        "ldreq r12,[sp,#4]\n"
        "addeq r11,r7,#256\n"
        "orreq r12,r12,#128\n"
        "8:\n"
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

    // Prefer a free or untranslated entry over evicting native code.
    unsigned victim=j_hand[h];
    for (unsigned i=0;i<J_WAYS;i++) {
        unsigned way=(i+victim)&(J_WAYS-1);
        if (!set[way].count) { victim=way; break; }
    }
    j_hand[h]=(victim+1)&(J_WAYS-1);
    struct j_block *b=set+victim;
    if (b->count) ++rpc_batch.evictions;
    *b=(struct j_block){.key=key,.fetch=rpc_entry(pc,0)-mappings[0],.heat=J_HEAT};
    return b;
}

static __attribute__((noinline,hot)) unsigned rpc_native(unsigned cycle)
{
    unsigned start=cycle, lastpc=0, last=0;
    unsigned psr_bit=cpsr==15, suffix=rpc_tag(0);
    uint32_t mask=arm.r15_mask, pc=PC;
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
        // A remap from ROM to RAM must not consult an uninitialized
        // snapshot. For RAM check every instruction, including aliases.
        if (b->immutable ? b->immutable!=src : memcmp(src,j_snapshot[slot],n*4)!=0) {
            b->heat=J_HEAT; b->count=0;
            ++rpc_batch.modified;
            break;
        }
        unsigned budget=rpc_batch.boundary-cycle;
        uint64_t result=j_chain(arm.reg,m->base,mappings[1],suffix,
                                (slot<<16)|budget,j_cache,j_pool,
                                j_snapshot[0],mask,2|psr_bit);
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
            lastpc=pc+index*4;
            last=src[index];
            cycle+=done;
        }
        if (ret&128) { ++rpc_batch.guards; break; }
        if (rpc_batch.boundary-cycle<2) break;
        pc=(arm.reg[15]-8)&mask;
        uint32_t key=pc|2|psr_bit;
        struct j_block *next=j_cache+b->link;
        // An evicted or indirect successor is never entered by address.
        // Look up the actual target and repeat all permission checks.
        if (next->key!=key) {
            next=j_lookup(key,pc);
            // A colliding lookup may have just evicted b. Never replace
            // a new cold entry's heat counter with a successor hint.
            if (b->count) {
                b->other=b->link;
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
