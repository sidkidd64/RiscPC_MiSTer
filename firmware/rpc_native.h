// SPDX-License-Identifier: GPL-2.0-only
// A32 backend for the MiSTer Cortex-A9. Stateless translations of hot,
// straight-line ARMv4 sequences. The interpreter retains interrupts, timing,
// exceptions, CP15, peripherals and the complete SA-110 instruction set.
//
// Entry uses four AAPCS arguments: r0 = guest reg[], r1 = current executable
// 1 KiB backing page, r2 = read/write grant tables, r3 = current permission
// tag suffix. r4 = guest R15 (includes PSR in 26-bit mode), r5 = guest CPSR.
// All guest register numbers select bounded offsets, never host registers.
// No guest addresses or words are ever used as host branch targets.
#if defined(__arm__) && !defined(RPC_DISABLE_NATIVE)
#include <sys/mman.h>
#include <unistd.h>
#include <stddef.h>

enum { J_SLOTS=4096, J_WORDS=256, J_MAX=24, J_HEAT=16 };
struct j_block {
    uint32_t key;
    uint16_t heat, count;
    uint32_t words[J_MAX];
};
static struct j_block j_cache[J_SLOTS];
static uint32_t *j_pool;
_Static_assert(sizeof(struct mapping)==8 && offsetof(struct mapping,base)==4, "A32 mapping layout");
_Static_assert(sizeof(mappings[0])==512, "A32 grant table layout");

struct j_emit {
    uint32_t code[J_WORDS];
    unsigned at, psr, exits[3*J_MAX], nexit;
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
static void j_flags(struct j_emit *e)
{
    je(e,0xe10f6000); // MRS r6,APSR
    je(e,0xe206620f); // AND r6,r6,#0xf0000000
    je(e,0xe3c0020f | e->psr*0x11000); // BIC psr,psr,#0xf0000000
    je(e,0xe1800006 | e->psr*0x11000); // ORR psr,psr,r6
}
// VA r6, optional writeback r7. All aborts occur before the first side
// effect. Only exact, current, untracked grants permit direct access.
// Store aliases of this block must exit to the live opcode decoder even
// if they came from a completely different virtual address.
static void j_address(struct j_emit *e,unsigned load,unsigned byte,unsigned span,unsigned n)
{
    unsigned displ = load ? 0 : 512;
    je(e,0xe3a0c000 | n);     // number completed if any guard fails
    je(e,0xe1a08526);         // r8 = va >> 10
    je(e,0xe0289826);         // r9 = r8 ^ (va >> 16)
    je(e,0xe209903f);         // AND r9,r9,#63
    je(e,0xe0829189);         // ADD r9,r2,r9,LSL #3
    je(e,0xe1838508);         // ORR r8,r3,r8,LSL #10
    je(e,0xe599a000 | displ); // LDR r10,[r9,#displ]
    je(e,0xe158000a);         // CMP r8,r10
    j_leave(e,1);             // BNE
    je(e,0xe599a004 | displ);
    if (!load) {
        je(e,0xe15a0001);     // CMP r10,r1
        j_leave(e,0);
    }
    je(e,0xe7e98056);         // UBFX r8,r6,#0,#10
    if (!byte) je(e,0xe3c88003);
    if (span>4) {
        je(e,0xe2889000 | (span-4));
        je(e,0xe3590b01);     // CMP r9,#1024
        j_leave(e,2);         // BHS
    }
    je(e,0xe08aa008);         // ADD r10,r10,r8
}

// Return -1 to leave the instruction to the interpreter, 0 to continue,
// 1 to end a basic block. The encoder emits only fixed instruction forms.
static int j_one(struct j_emit *e,uint32_t opcode,unsigned n)
{
    unsigned group=(opcode>>25)&7, op=(opcode>>21)&15;
    unsigned s=(opcode>>20)&1, cond=opcode>>28, test=op>=8 && op<=11;
    unsigned pre=(opcode>>24)&1, up=(opcode>>23)&1, byte=(opcode>>22)&1;
    unsigned update=(opcode>>21)&1;
    if (cond==15) return -1;
    if (cond!=14) je(e,0xe128f000 | e->psr); // MSR APSR_nzcvq,psr
    unsigned skip=e->at;
    if (cond!=14) je(e,((cond^1)<<28)|0x0a000000);
    int end=0;
    if (!group && (opcode&0x0ff000f0)==0x90) {
        if (MULRD==15 || MULRM==15 || MULRS==15 || MULRD==MULRM) return -1;
        j_load(e,6,MULRM);
        j_load(e,7,MULRS);
        je(e,0xe0080796); // MUL r8,r6,r7
        j_store(e,MULRD,8);
    } else if (group<=1) {
        unsigned unary=op==13 || op==15;
        if ((test && !s) || (s && RD==15) || (!group && (opcode&16))) return -1;
        if (!unary && RN==15) return -1;
        if (!group && RM==15 && (opcode&0xff0)) return -1;
        // The shifted-register carry corner cases stay with RPCEmu.
        if (!group && (opcode&0xff0) && (s || !(opcode&0xf80))) return -1;
        if (cond==14 && (s || (op>=5 && op<=7))) je(e,0xe128f000 | e->psr);
        if (!unary) j_load(e,6,RN);
        if (!group) j_load(e,7,RM);
        unsigned operand=group ? (0x02000000 | (opcode&4095)) : ((opcode&0xfe0)|7);
        je(e,0xe0000000 | (op<<21) | (s<<20) | (unary?0:6<<16) |
             (test?0:8<<12) | operand);
        if (s) j_flags(e);
        if (!test) {
            if (RD==15) { j_pc(e); end=1; }
            else j_store(e,RD,8);
        }
    } else if (group==2 || group==3) {
        if (RN==15 || RD==15 || (!pre && update) || (s && RD==RN && (!pre || update)))
            return -1;
        if (group==3 && ((opcode&0x70) || RM==15)) return -1;
        j_load(e,6,RN);
        if (group==2) j_li(e,8,opcode & 4095);
        else j_load(e,8,RM);
        je(e,(up ? 0xe0867008:0xe0467008) | (group==3 ? (opcode&0xf80):0));
        if (pre) je(e,0xe1a06007);
        j_address(e,s,byte,4,n);
        if (s) {
            je(e,byte ? 0xe5da8000 : 0xe59a8000);
            if (!byte) {
                je(e,0xe1a06186); // LSL r6,r6,#3
                je(e,0xe1a08678); // ROR r8,r8,r6
            }
            j_store(e,RD,8);
        } else {
            j_load(e,8,RD);
            je(e,byte ? 0xe5ca8000 : 0xe58a8000);
        }
        if (!pre || update) j_store(e,RN,7);
    } else if (group==4) {
        unsigned list=opcode&65535, span=4*__builtin_popcount(list);
        if (byte || RN==15 || !(list&0x7fff) || (!s && (list&0x8000)) ||
            (update && (list&(1u<<RN)))) return -1;
        j_load(e,6,RN);
        je(e,(up ? 0xe2867000 : 0xe2467000) | span);
        if (!up) je(e,0xe1a06007);
        if (pre==up) je(e,0xe2866004);
        j_address(e,s,0,span,n);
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
        j_li(e,8,(uint32_t)((int32_t)(opcode<<8)>>6));
        je(e,0xe0848008);
        j_pc(e);
        end=1;
    } else return -1;
    if (cond!=14) j_patch(e,skip);
    je(e,0xe2844004); // advance pipelined guest PC
    return end;
}

static __attribute__((noinline,cold)) void j_compile(struct j_block *block,
        unsigned slot,uint32_t pc,const uint32_t *src)
{
    struct j_emit e={.psr=cpsr==15?4:5};
    je(&e,0xe92d47f0); // PUSH {r4-r10,lr}
    je(&e,0xe590403c); // R15
    je(&e,0xe5905040); // CPSR
    unsigned n=0;
    // At most 64 words per operation (including a 16-register transfer).
    // Stay entirely within the current subpage or return to the decoder.
    while (n<J_MAX && (pc&1023)+4*n<1024 && e.at<=J_WORDS-72) {
        unsigned at=e.at;
        int result=j_one(&e,src[n],n);
        if (result<0) { e.at=at; break; }
        ++n;
        if (result) break;
    }
    if (n<3) { block->heat=0; return; }
    je(&e,0xe3a0c000 | n);
    for (unsigned i=0;i<e.nexit;i++) j_patch(&e,e.exits[i]);
    j_store(&e,15,4);
    j_store(&e,16,5);
    je(&e,0xe1a0000c);
    je(&e,0xe8bd87f0); // POP {r4-r10,pc}
    const unsigned size=sizeof(e.code);
    if (!j_pool) {
        if (sysconf(_SC_PAGESIZE)!=4096) goto unavailable;
        j_pool=mmap(NULL,J_SLOTS*size,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
        if (j_pool==MAP_FAILED) { j_pool=NULL; goto unavailable; }
    }
    // One CPU thread, no code running during publication. The store is
    // never writable and executable at once. Sibling slots keep their bytes.
    uint32_t *dst=j_pool + slot*J_WORDS;
    void *page=(void *)((uintptr_t)dst & ~(uintptr_t)4095);
    if (mprotect(page,4096,PROT_READ|PROT_WRITE)) goto unavailable;
    memcpy(dst,e.code,e.at*4);
    if (mprotect(page,4096,PROT_READ|PROT_EXEC)) goto unavailable;
    __builtin___clear_cache((char *)dst,(char *)(dst+e.at));
    memcpy(block->words,src,n*4);
    block->count=n;
    ++rpc_batch.blocks;
    return;
unavailable:
    rpc_batch.no_native=1;
    fputs("Native code storage unavailable, continuing with decoded instructions.\n",stderr);
}

typedef unsigned (*j_fn)(uint32_t *,const uint32_t *,struct mapping *,unsigned);
static __attribute__((noinline,hot)) unsigned rpc_native(unsigned cycle)
{
    unsigned start=cycle, lastpc=0, last=0;
    while (rpc_batch.boundary-cycle>=3) {
        uint32_t pc=PC, key=pc | (cpsr==15);
        unsigned slot=((pc>>2) ^ (pc>>13) ^ (pc>>21)) & (J_SLOTS-1);
        struct j_block *b=j_cache+slot;
        if (b->key!=key) {
            b->key=key;
            b->heat=1; b->count=0;
            break;
        }
        if (!b->count && ++b->heat<J_HEAT) break;
        struct mapping *m=rpc_entry(pc,0);
        if (m->tag!=rpc_tag(pc)) break;
        const uint32_t *src=m->base+((pc>>2)&255);
        if (!b->count) {
            j_compile(b,slot,pc,src);
            if (!b->count) break;
        }
        unsigned n=b->count;
        if (n>rpc_batch.boundary-cycle) break;
        // Validate RAM and ROM alike on every entry, also after remapping.
        if (memcmp(src,b->words,n*4)) {
            b->heat=0; b->count=0;
            break;
        }
        j_fn run=(j_fn)(j_pool+slot*J_WORDS);
        unsigned done=run(arm.reg,m->base,mappings[1],rpc_tag(0));
        if (done) {
            lastpc=pc+(done-1)*4;
            last=src[done-1];
            cycle+=done;
        }
        if (done<n) break;
    }
    if (cycle!=start) {
        rpc_instruction(lastpc,last,cycle-1);
        rpc_batch.translated += cycle-start;
        rpc_batch.accelerated += cycle-start;
    }
    return cycle;
}
#endif

static inline unsigned rpc_execute(unsigned cycle)
{
#if defined(__arm__) && !defined(RPC_DISABLE_NATIVE)
    if (!rpc_batch.no_native && !rpc_batch.old_burst && arm.stm_writeback_at_end) {
        cycle=rpc_native(cycle);
        if (cycle==rpc_batch.boundary) return cycle;
    }
#endif
    return rpc_batch.old_burst ? rpc_burst47(cycle) : rpc_burst(cycle);
}
