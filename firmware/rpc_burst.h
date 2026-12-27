// SPDX-License-Identifier: GPL-2.0-only
// Cache decode work only. Every dispatch reads the current opcode and validates
// the full word. This works even for writes through a second VA, including the
// next instruction in this very burst. No cache entry contains a memory grant.
// The pointer in a decoded cell can only come from the labels in rpc_burst.
struct rpc_uop {
    void *handler;
    uint32_t word, arg;
    uint8_t rd, rn, rm, n; // or up to four LDM/STM indices
};
// One decoded word per fetch-grant word (1 MiB on the DE10-Nano).
// As in the original CPU, there is only one thread executing ARM code.
// GNU label addresses are valid across calls to this one non-cloned function.
static struct rpc_uop rpc_ops[RPC_GRANTS][256];

// Defined below this include in the upstream CPU.
static uint32_t shift3(uint32_t);
static inline uint32_t shift4(uint32_t);

static __attribute__((noinline,noclone,hot,used,section("rpc_decode"))) unsigned rpc_burst(unsigned cycle)
{
    const unsigned limit = rpc_batch.boundary, start = cycle;
    uint32_t mask = arm.r15_mask;
    uint32_t r15 = arm.reg[15], opcode, pc, d, addr, wb, *p;
    uint32_t last = 0, lastpc = 0, lhs, rhs;
    struct rpc_uop *cell;
    const uint32_t *insn;
    static void *const alu[16][6] = {
#define ALU_TYPES(M) M(0,and_,x&y) M(1,eor,x^y) M(2,sub,x-y) M(3,rsb,y-x) M(4,add,x+y) \
        M(12,orr,x|y) M(13,mov,y) M(14,bic,x&~y) M(15,mvn,~y)
#define TARGET(op,name,value) [op] = { &&name##imm, &&name##reg, &&name##lsl, \
        &&name##lsr, &&name##asr, &&name##ror },
        ALU_TYPES(TARGET)
#undef TARGET
    };
    static void *const transfer[2][4] = {
        { &&store1, &&store2, &&store3, &&store4 },
        { &&load1, &&load2, &&load3, &&load4 }
    };
    static void *const pop[] = { NULL, &&pop2, &&pop3, &&pop4 };
    static void *const loadstore[] = { &&str, &&ldr, &&strb, &&ldrb };
    goto dispatch;

    // FINISH is for sequential operations only, including failed predicates.
    // The limit check precedes the next live fetch. At the end of each 1 KiB
    // grant or on a branch (JUMP), refresh both pointers from the actual PC.
    // The flag bits in R15 never change the address part of a 26-bit PC.
#define FINISH() do { \
    lastpc = pc; last = opcode; r15 += 4; \
    if (++cycle == limit) goto stop; \
    pc += 4; \
    if (!(pc & 1023)) goto page; \
    ++cell; \
    opcode = *++insn; \
    if (cell->word != opcode) goto decode; \
    if ((opcode >> 28) != 14) goto cond; \
    goto *cell->handler; \
} while(0)
#define JUMP() do { \
    lastpc = pc; last = opcode; r15 += 4; \
    if (++cycle == limit) goto stop; \
    goto dispatch; \
} while (0)
dispatch:
#if defined(__arm__) && !defined(RPC_DISABLE_NATIVE)
    // A cold, short or untranslatable prefix should not exclude all hot
    // callees from the rest of the timing slice.
    if (!rpc_batch.no_native && arm.stm_writeback_at_end && limit-cycle>=2) {
        arm.reg[15] = r15;
        uint64_t run = rpc_native(cycle);
        unsigned next = (unsigned)run;
        // The native dispatcher has already committed R15 and the final
        // fetch. Avoid repeating that work in the decoder on a full slice.
        if (next == limit) {
            rpc_batch.accelerated += next-start;
            return next;
        }
        if (next != cycle) {
            cycle = next;
            r15 = arm.reg[15];
#ifdef RPC_VECTOR83
            // A completed native bridge may have changed address width.
            mask=arm.r15_mask;
#endif
            // Native dispatch validates AL or a taken SWI/return predicate.
            // Other words use the ordinary predicate and decoder path.
            // The direct handlers retire exactly
            // one instruction and use the original exception hooks.
            if (run>>32) {
                opcode=(unsigned)(run>>32);
                if (opcode==J_SCALAR_READ) {
                    // The next instruction in arm_exec is precisely this
                    // load. rpc_execute restores the 100-step boundary
                    // before any device or MMU side effects are possible.
                    rpc_batch.accelerated+=cycle-start;
                    return cycle;
                }
                pc=(r15-8)&mask;
                if ((opcode&0x0f000000u)==0x0f000000u) {
                    ++rpc_batch.direct_calls;
                    goto guest_call;
                }
                if ((opcode&0x0ffffff0)==0x01b0f000) {
                    ++rpc_batch.direct_returns;
                    goto restore_psr;
                }
                if (((opcode>>25)&7)==4) {
                    // Live, predicate-checked LDM^ with PC. Read from the current bank
                    // before restoring status. rpc_multiple validates the
                    // whole aligned span and never commits a failed load.
                    unsigned bytes=arm_ldm_stm_offset(opcode);
                    addr=arm.reg[RN];
                    wb=(opcode&(1u<<23)) ? addr+bytes : addr-bytes;
                    if (!(opcode&(1u<<23))) addr=wb;
                    if ((((opcode>>23)^(opcode>>24))&1)==0) addr+=4; // IB or DA
                    rpc_instruction(pc,opcode,cycle);
                    if (!rpc_multiple(opcode,addr,wb)) {
                        rpc_batch.accelerated+=cycle-start;
                        return cycle;
                    }
                    ++rpc_batch.direct_ldm;
                    mask=arm.r15_mask;
                    r15=arm.reg[15];
                    JUMP();
                }
                ++rpc_batch.direct_psr;
                goto status_write;
            }
            lastpc = rpc_batch.fetch_pc;
            last = rpc_batch.fetch_op;
        }
    }
#endif
page:
    pc = (r15 - 8) & mask;
    if ((pc >> 10) != pccache) {
        struct mapping *m = rpc_entry(pc,0);
        if (m->tag != rpc_tag(pc)) goto stop;
        pccache = pc >> 10;
        pccache2 = m->base;
    }
    cell = &rpc_ops[rpc_entry(pc,0)-mappings[0]][(pc >> 2) & 255];
    insn = pccache2 + ((pc >> 2) & 255);
    opcode = *insn;
    if (cell->word != opcode) goto decode;
cond:
    if ((opcode >> 28) == 14 ||
        flaglookup[opcode >> 28][(cpsr == 15 ? r15 : arm.reg[16]) >> 28]) {
        if (!opcode) goto stop; // no handler for the zero-initialized marker
        goto *cell->handler;
    }
    FINISH();

    // A cached no-flags data operation already knows the shifter and
    // register indices. PC operands and special shifts stay in alu_other.
#define DATA(label,operand,value) \
    label: { \
        uint32_t x = arm.reg[cell->rn], y = (operand); \
        (void)x; /* MOV and MVN ignore Rn. */ \
        arm.reg[cell->rd] = (value); \
        FINISH(); \
    }
#define EXEC(op,name,value) \
    DATA(name##imm, cell->arg, value) \
    DATA(name##reg, arm.reg[cell->rm], value) \
    DATA(name##lsl, arm.reg[cell->rm] << cell->n, value) \
    DATA(name##lsr, arm.reg[cell->rm] >> cell->n, value) \
    DATA(name##asr, (int32_t)arm.reg[cell->rm] >> cell->n, value) \
    DATA(name##ror, rotate_right32(arm.reg[cell->rm],cell->n), value)
    ALU_TYPES(EXEC)
#undef DATA
#undef EXEC
#undef ALU_TYPES
zero: // Match RPCEmu on SA-110 when MUL has Rd == Rm.
    arm.reg[cell->rn] = 0;
    FINISH();
mul:
    arm.reg[cell->rn] = arm.reg[cell->rm]*arm.reg[cell->n];
    FINISH();
movpc:
    r15 = ((arm.reg[cell->rm]+4)&mask)|(r15&~mask);
    JUMP();
getpc:
    arm.reg[cell->rd] = r15;
    FINISH();
b:
    r15 = ((r15 + cell->arg) & mask) | (r15 & ~mask);
    JUMP();
bl:
    arm.reg[14] = r15 - 4;
    r15 = ((r15 + cell->arg) & mask) | (r15 & ~mask);
    JUMP();
tst:
    arm.reg[15] = r15;
    arm_flags_logical(arm.reg[cell->rn] & arm_imm_cflag(opcode));
    r15 = arm.reg[15];
    FINISH();
cmp:
    arm.reg[15] = r15;
    d = arm.reg[cell->rn]-cell->arg;
    arm_flags_sub(arm.reg[cell->rn],cell->arg,d);
    r15 = arm.reg[15];
    FINISH();

#define ACCESS(name,kind,expr) \
    name: \
        addr = arm.reg[cell->rn] + cell->arg; \
        p = rpc_scalar(addr,kind); \
        if (!p) { \
            if ((kind)!=2 || !rpc_vram_write(addr,arm.reg[cell->rd],opcode&(1u<<22),pc)) goto stop; \
            FINISH(); \
        } \
        expr; \
        FINISH()
    ACCESS(ldr,1,arm.reg[cell->rd] = arm_ldr_rotate(*p,addr));
    ACCESS(ldrb,1,arm.reg[cell->rd] = ((uint8_t*)p)[addr&3]);
    ACCESS(str,2,*p = arm.reg[cell->rd]);
    ACCESS(strb,2,((uint8_t*)p)[addr&3] = arm.reg[cell->rd]);
#undef ACCESS

    // Small register lists can keep all four register numbers in the cell.
    // IA and DB cover stack and forward transfers. SA-110 does load
    // writeback before transferring any register, store writeback after.
    // RN comes from the live opcode because the cell can hold a list.
#define MULTI(addrbase,kind,count) \
    addr = arm.reg[RN] + (addrbase); \
    if ((addr & 1023) > 1024-4*(count)) goto stop; \
    p = rpc_scalar(addr,kind); \
    if (!p) { \
        if ((kind)!=2 || !rpc_vram_stm(opcode,addr&~3u,pc)) goto stop; \
        WRITEBACK(); \
        FINISH(); \
    }
#define WRITEBACK() if (opcode & (1u<<21)) arm.reg[RN] += cell->arg
#define READ(i,r) arm.reg[cell->r] = p[i];
#define WRITE(i,r) p[i] = arm.reg[cell->r];
#define FIRST(op) op(0,rd)
#define SECOND(op) FIRST(op) op(1,rm)
#define THIRD(op) SECOND(op) op(2,n)
#define FOURTH(op) THIRD(op) op(3,rn)
#define TRANSFER(nr,each) \
    load##nr: \
        MULTI((opcode & (1u<<23)) ? 0 : cell->arg,1,nr); \
        WRITEBACK(); \
        each(READ) \
        FINISH(); \
    store##nr: \
        MULTI((opcode & (1u<<23)) ? 0 : cell->arg,2,nr); \
        each(WRITE) \
        WRITEBACK(); \
        FINISH()
    TRANSFER(1,FIRST);
    TRANSFER(2,SECOND);
    TRANSFER(3,THIRD);
    TRANSFER(4,FOURTH);
#define POP(nr,each) \
    pop##nr: \
        MULTI((opcode & (1u<<23)) ? 0 : cell->arg,1,nr); \
        WRITEBACK(); \
        each(READ) \
        if (opcode & (1u<<22)) { d = p[(nr)-1]; goto loaded_psr; } \
        r15 = ((p[(nr)-1] + 4) & mask) | (r15 & ~mask); \
        JUMP()
    POP(2,FIRST);
    POP(3,SECOND);
    POP(4,THIRD);
#undef POP
#undef TRANSFER
#undef READ
#undef WRITE
#undef FIRST
#undef SECOND
#undef THIRD
#undef FOURTH
#undef WRITEBACK
#undef MULTI
multi:
    arm.reg[15] = r15;
    // A reserved SPSR mode can stop inside arm_write_r15().
    if (opcode & (1u<<22)) rpc_instruction(pc,opcode,cycle);
    addr = arm.reg[cell->rn];
    wb = addr+cell->arg;
    if (!(opcode & (1u<<23))) addr = wb+((opcode & (1u<<24))?0:4);
    else if (opcode & (1u<<24)) addr += 4;
    if (!rpc_multiple(opcode,addr,wb)) goto stop;
    if (opcode & (1u<<22)) mask = arm.r15_mask;
    r15 = arm.reg[15];
    JUMP();

    // Keep exception entry/return in the decoded loop. There is no
    // pending interrupt here (rpc_execute only admits event==0) and the
    // hooks do not access MMIO. Use the same guest vectors, register
    // banks and debug PC as the scalar path. An armed trace must take
    // effect at the very next fetch, never one instruction later.
guest_call:
    arm.reg[15] = r15;
    rpc_instruction(pc,opcode,cycle);
    if ((opcode & 0x0f000000)==0x0f000000) {
        // Keep the common USR/SVC transition in this dispatcher. Run
        // the same instrumentation before touching any guest state.
        unsigned old=arm.mode;
        if (!rpc_midi_direct88(opcode)) {
            if (prog32 && rpc_svc_ready(old)) {
                rpc_swi_prepare(opcode);
                rpc_svc_swap(old);
                rpc_set_vector(old,SUPERVISOR,0x0c);
            } else opSWI(opcode);
        }
    } else fpaopcode(opcode);
    if (!rpc_batch.boundary || rpc_batch.trace) {
        arm.reg[15] += 4;
        rpc_batch.accelerated += cycle+1-start;
        return cycle+1;
    }
    mask = arm.r15_mask;
    r15 = arm.reg[15];
    // Enter the vector through the decoded fetch cache. A one-word
    // vector stub rarely justifies a second native dispatch lookup.
    lastpc=pc; last=opcode; r15+=4;
    if (++cycle==limit) goto stop;
    // RISC OS often vectors through LDR pc,[pc,#imm]. Both the stub
    // and its literal are writable by the guest. Read both live with
    // separate fetch/read permissions in the exception mode. Never
    // cross the instruction budget, even for this one-word vector.
    pc = (r15 - 8) & mask;
    if (pc <= 8 && ARM_MODE_32(arm.mode)) {
        const struct mapping *m=mappings[0];
        if (m->tag==rpc_tag(0)) {
            opcode=m->base[pc>>2];
            if ((opcode&0xfffff003u)==0xe59ff000u) {
                // Both addresses are below 64 KiB, so the folded data
                // index is the plain subpage. A literal can be on the
                // next page and never inherits executable permission.
                unsigned literal=pc+8+(opcode&4095);
                const struct mapping *data=mappings[1]+(literal>>10);
                if (data->tag==rpc_tag(literal)) {
                    r15=(data->base[(literal>>2)&255]+4)&mask;
                    JUMP();
                }
            } else if (opcode==0xe1b0f00e) {
                // A direct MOVS pc,lr enters the normal return handler
                // with exactly the same fetch state as the decoder.
                pccache=0;
                pccache2=m->base;
                goto restore_psr;
            }
        }
    }
    goto page;
restore_psr:
    d = arm.reg[RM];
loaded_psr:
    arm.reg[15] = r15;
    rpc_instruction(pc,opcode,cycle);
    if (!rpc_leave_exception(d)) arm_write_r15(opcode,d);
    mask = arm.r15_mask;
    r15 = arm.reg[15];
    JUMP();
read_psr:
    // RPCEmu also refreshes the 26-bit CPSR shadow on MRS Rd,CPSR.
    if (opcode & (1u<<22)) {
        arm.reg[15] = r15;
        arm.reg[RD] = arm_read_spsr();
    } else {
        if (!ARM_MODE_32(arm.mode))
            arm.reg[16] = (r15 & 0xf0000003u) | ((r15 >> 20) & 0xc0);
        arm.reg[RD] = arm.reg[16];
    }
    FINISH();
status_write:
    // A native tail does not have a decoded cell. Recompute the operand
    // from the live opcode. Use RPCEmu's bank/mask conversion and publish
    // the precise PC before a potentially invalid mode. Any change to
    // memmode invalidates the old fetch before dispatch. No pending IRQ
    // can enter this path, even if the instruction clears the I bit.
    arm.reg[15]=r15;
    rpc_instruction(pc,opcode,cycle);
    rhs=(opcode&(1u<<25)) ? arm_imm(opcode) :
        (opcode&0xff0) ? shift4(opcode) : arm.reg[RM];
    if (opcode&(1u<<20)) {
        lhs=GETADDR(RN);
        switch ((opcode>>21)&3) {
        case 0: d=lhs&rhs; break;
        case 1: d=lhs^rhs; break;
        case 2: d=lhs-rhs; break;
        default: d=lhs+rhs; break;
        }
        arm_compare_rd15(opcode,d);
    } else if (opcode&(1u<<22)) arm_write_spsr(opcode,rhs);
    else arm_write_cpsr(opcode,rhs);
    mask = arm.r15_mask;
    r15 = arm.reg[15];
    JUMP();

    // Retain the remaining v47 operations. Uncommon PSR, device,
    // privilege and shifted forms leave the burst without side effects.
memory: {
        unsigned mode = opcode & 0x01200000;
        uint32_t base = RN == 15 ? r15 & mask : arm.reg[RN];
        uint32_t delta = opcode & 4095;
        if (opcode & (1u<<25)) {
            arm.reg[15] = r15;
            delta = opcode & 0xff0 ? shift4(opcode) : arm.reg[RM];
        }
        uint32_t wb = (opcode & (1u<<23)) ? base + delta : base - delta;
        uint32_t va = (opcode & (1u<<24)) ? wb : base;
        unsigned load = opcode & (1u<<20), byte = opcode & (1u<<22);
        uint32_t *p = rpc_scalar(va,load ? 1 : 2);
        if (!p) {
            if (load || !rpc_vram_write(va,arm.reg[RD],byte,pc)) goto stop;
        } else if (load) {
            d = byte ? ((uint8_t*)p)[va&3] : arm_ldr_rotate(*p,va);
        } else {
            if (byte) ((uint8_t*)p)[va&3] = arm.reg[RD];
            else *p = arm.reg[RD];
        }
        if (mode != 0x01000000) arm.reg[RN] = wb;
        if (load) {
            // A vector or jump table can branch through an ordinary data
            // grant. Use the live, rotated word and keep the 26-bit PSR.
            if (RD == 15) {
                r15 = ((d + 4) & mask) | (r15 & ~mask);
                JUMP();
            }
            arm.reg[RD] = d;
        }
        FINISH();
    }

alu_other:
    // The core shifters read R15 and C directly, and shift3 can modify C.
    // Leave all S-to-PC operations (including 26-bit PSR writes) untouched.
    if (RD == 15 && (opcode & (1u<<20))) goto stop;
    arm.reg[15] = r15;
    lhs = (RN == 15 ? r15 & mask : arm.reg[RN]);
    unsigned kind = (opcode >> 20) & 31;
    if ((kind & 1) && (kind < 4 || kind == 17 || kind == 19 || kind > 23)) {
        rhs = opcode & (1u<<25) ? arm_imm_cflag(opcode) :
              opcode & 0xff0 ? shift3(opcode) : arm.reg[RM];
    } else {
        rhs = opcode & (1u<<25) ? cell->arg :
              opcode & 0xff0 ? shift4(opcode) : arm.reg[RM];
    }
    switch (kind) {
    case 0:  d = lhs & rhs; break;
    case 2:  d = lhs ^ rhs; break;
    case 4:  d = lhs - rhs; break;
    case 6:  d = rhs - lhs; break;
    case 8:  d = lhs + rhs; break;
    case 10: d = lhs + rhs + !!((cpsr == 15 ? r15 : arm.reg[16]) & CFLAG); break;
    case 12: d = lhs - rhs - !((cpsr == 15 ? r15 : arm.reg[16]) & CFLAG); break;
    case 14: d = rhs - lhs - !((cpsr == 15 ? r15 : arm.reg[16]) & CFLAG); break;
    case 24: d = lhs | rhs; break;
    case 26: d = rhs; break;
    case 28: d = lhs & ~rhs; break;
    case 30: d = ~rhs; break;
    case 5: case 21:
        d = lhs - rhs;
        arm_flags_sub(lhs,rhs,d);
        r15 = arm.reg[15];
        if (opcode & (1u<<24)) goto finish;
        break;
    case 7:
        d = rhs - lhs;
        arm_flags_sub(rhs,lhs,d);
        r15 = arm.reg[15];
        break;
    case 9: case 23:
        d = lhs + rhs;
        arm_flags_add(lhs,rhs,d);
        r15 = arm.reg[15];
        if (opcode & (1u<<24)) goto finish;
        break;
    case 11:
        d = lhs + rhs + CFSET;
        arm_flags_adc(lhs,rhs,d);
        r15 = arm.reg[15];
        break;
    case 13:
        d = lhs - rhs - !CFSET;
        arm_flags_sbc(lhs,rhs,d);
        r15 = arm.reg[15];
        break;
    case 15:
        d = rhs - lhs - !CFSET;
        arm_flags_sbc(rhs,lhs,d);
        r15 = arm.reg[15];
        break;
    case 1: case 3: case 17: case 19:
    case 25: case 27: case 29: case 31:
        switch ((opcode >> 21) & 7) {
        case 0: d = lhs & rhs; break;
        case 1: d = lhs ^ rhs; break;
        case 4: d = lhs | rhs; break;
        case 5: d = rhs; break;
        case 6: d = lhs & ~rhs; break;
        default: d = ~rhs; break;
        }
        arm_flags_logical(d);
        r15 = arm.reg[15];
        if ((opcode & 0x01800000) == 0x01000000) goto finish;
        break;
    default: goto stop;
    }
    if (RD == 15) {
        r15 = ((d + 4) & mask) | (r15 & ~mask);
        JUMP();
    }
    arm.reg[RD] = d;
finish:
    FINISH();

decode: {
    // A decoder miss has no architectural effects. Only the instruction,
    // never PC, flags, guest memory or the current MMU mapping, is cached.
    void *handler = &&stop;
    cell->word = opcode;
    cell->rn = RN; cell->rd = RD; cell->rm = RM;
    cell->n = (opcode>>7)&31;
    switch ((opcode >> 25) & 7) {
    case 0: case 1: {
        if ((opcode & 0x0ff000f0) == 0x90 && MULRD != 15 && MULRS != 15 && MULRM != 15) {
            cell->n = MULRS;
            handler = MULRD == MULRM ? &&zero : &&mul;
            break;
        }
        if ((opcode & 0x0fff0fff) == 0x01a0000f && RD != 15) { handler = &&getpc; break; }
        if ((opcode & 0x0ffffff0) == 0x01a0f000 && RM != 15) { handler = &&movpc; break; }
        if ((opcode & 0x0ffffff0) == 0x01b0f000 && RM != 15) { handler = &&restore_psr; break; }
        if (!(opcode & (1u<<25)) && (opcode & 0x90)==0x90) break;
        if (RD != 15 && (opcode & 0x0fbf0fff) == 0x010f0000) {
            handler = &&read_psr;
            break;
        }
        handler = &&alu_other;
        if (opcode & (1u<<25)) cell->arg = arm_imm(opcode);
        if (rpc_psr_tail(opcode)) {
            handler = &&status_write;
            break;
        }
        if (RN == 15 || RD == 15) break;
        unsigned op = (opcode>>21)&15;
        if (opcode & (1u<<25)) {
            if (opcode & (1u<<20)) {
                if (op == 8) handler = &&tst;
                if (op == 10) handler = &&cmp;
            } else if (alu[op][0]) handler = alu[op][0];
        } else if (RM != 15 && !(opcode & ((1u<<20)|0x10))) {
            if (alu[op][1] && (cell->n || !(opcode & 0x60)))
                handler = alu[op][(opcode & 0xfe0) ? 2+((opcode>>5)&3) : 1];
        }
        break;
    }
    case 2: case 3:
        if ((opcode & 0x01200000) == 0x00200000 ||
            (RN == 15 && (opcode & 0x01200000) != 0x01000000)) break;
        if ((opcode & (1u<<25)) && ((opcode & 0x10) || RM == 15)) break;
        if (RD == 15) {
            if ((opcode & 0x00500000) == 0x00100000) handler = &&memory;
            break;
        }
        handler = &&memory;
        if (!(opcode & (1u<<25)) && (opcode & 0x01200000) == 0x01000000 && RN != 15) {
            cell->arg = (opcode&4095)*((opcode&(1u<<23))?1u:-1u);
            handler = loadstore[(opcode>>20&1)|(opcode>>21&2)];
        }
        break;
    case 4:
        // An LDM^ list ending in PC loads current-bank registers first,
        // like POP, then restores PSR. Never use POP for a user-bank list.
        if (!(opcode & (1u<<22)) ||
            ((opcode & 0x00508000) == 0x00508000 && RN!=15)) {
            cell->arg = arm_ldm_stm_offset(opcode)*((opcode&(1u<<23))?1u:-1u);
            handler = &&multi;
            unsigned load = (opcode >> 20) & 1, regs = opcode & 65535;
            unsigned len = arm_ldm_stm_offset(opcode) / 4;
            unsigned mode = (opcode >> 23) & 3;
            if (len && len <= 4 && RN != 15 && (!(regs & 0x8000) || (load && len > 1)) &&
                (load || arm.stm_writeback_at_end) &&
                (mode == 1 || mode == 2)) {
                handler = (regs & 0x8000) ? pop[len-1] : transfer[load][len-1];
                cell->rd = __builtin_ctz(regs); regs &= regs - 1;
                if (len >= 2) {cell->rm = __builtin_ctz(regs); regs &= regs - 1;}
                if (len >= 3) {cell->n = __builtin_ctz(regs); regs &= regs - 1;}
                if (len >= 4) {cell->rn = __builtin_ctz(regs);}
            }
        }
        break;
    case 5:
        cell->arg = (uint32_t)((int32_t)(opcode<<8)>>6)+4;
        handler = (opcode & (1u<<24))?&&bl:&&b;
        break;
    case 6: case 7:
        if ((opcode & 0x0f000000)==0x0f000000) handler=&&guest_call;
#ifdef FPA
        else if ((opcode & 0xf00)==0x100 ||
                 (opcode & 0x0e000f00)==0x0c000200) handler=&&guest_call;
#endif
        break;
    }
    cell->handler = handler;
    goto cond;
}
stop:
    // Precise last completed PC/opcode, even on an unsupported operation
    // or a miss before entering the next grant.
    arm.reg[15] = r15;
    if (start != cycle) {
        rpc_instruction(lastpc,last,cycle-1);
        rpc_batch.accelerated += cycle-start;
    }
    return cycle;
#undef FINISH
#undef JUMP
}

static inline unsigned rpc_execute(unsigned cycle)
{
    if (__builtin_expect(rpc_batch.boot_poll,0)) {
        unsigned end=rpc_boot_repeat(cycle,pccache2);
        if (end!=cycle) return end;
    }
    // A masked IRQ can stay pending for a whole sound bank. Only native
    // bodies are safe here: no device work or writes to the mode or masks.
    // Keep FIQ, abort, reference, tracing and decoded execution scalar.
    // A pending line never skips the device boundaries at 0 and 100.
    if (__builtin_expect(arm.event != 0, 0)) {
#if defined(__arm__) && !defined(RPC_DISABLE_NATIVE)
        if (arm.event != 1 || rpc_batch.no_native || rpc_batch.old_burst ||
            rpc_batch.trace || !arm.stm_writeback_at_end ||
            rpc_batch.boundary-cycle < 2) return cycle;
        unsigned short_pc = cpsr == 15;
        if (short_pc && PC >= 0x03fffc00u) return cycle;
        uint32_t psr = short_pc ? arm.reg[15] >> 20 : arm.reg[16];
        if (!(psr & 0x80)) return cycle;
        unsigned end = (unsigned)rpc_native(cycle);
        if (end != cycle) {
            // RPCEmu mirrors 26-bit I/F into R16 before the final
            // pipeline increment, which can carry into those bits.
            if (short_pc) arm.reg[16] = (arm.reg[16] & ~0xc0u) | (psr & 0xc0);
            rpc_batch.accelerated += end-cycle;
            rpc_batch.masked += end-cycle;
        }
        return end;
#else
        return cycle;
#endif
    }
    if (rpc_batch.old_burst) return rpc_burst47(cycle);
    unsigned end = rpc_burst(cycle);
    // Only granted memory can be touched in a burst. On an early exit
    // restore the midpoint BEFORE the scalar instruction, which may arm
    // the keyboard, FDC or IDE through MMIO. No device-specific hooks.
    if (cycle == 0 && rpc_batch.boundary == 200) {
        if (end < 100) rpc_batch.boundary = 100;
        else ++rpc_batch.quiet;
    }
    return end;
}
