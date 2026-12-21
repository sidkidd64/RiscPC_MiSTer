// SPDX-License-Identifier: GPL-2.0-only
// Cache decode work only. Every dispatch reads the current opcode and validates
// the full word. This works even for writes through a second VA, including the
// next instruction in this very burst. No cache entry contains a memory grant.
// The pointer in a decoded cell can only come from the labels in rpc_burst.
struct rpc_uop {
    void *handler;
    uint32_t word, arg;
    uint8_t rd,rn,rm,n;
};
static struct rpc_uop rpc_ops[64][256];

static __attribute__((noinline,noclone,hot)) unsigned rpc_burst(unsigned cycle)
{
    const unsigned limit = rpc_batch.boundary, start = cycle;
    const uint32_t mask = arm.r15_mask;
    uint32_t r15 = arm.reg[15], opcode, pc, d, addr, wb, *p;
    uint32_t last = 0, lastpc = 0, lhs, rhs;
    struct rpc_uop *cell;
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
    goto page;

    // This macro includes an indirect branch site per handler. The guest PC
    // and instruction count advance once per completed operation.
#define FINISH() do { \
    lastpc = pc; last = opcode; r15 += 4; \
    if (++cycle == limit) goto stop; \
    pc = (r15-8)&mask; \
    if ((pc >> 10) != pccache) goto page; \
    ++cell; \
    opcode = pccache2[(pc >> 2) & 255]; \
    if (cell->word != opcode) goto decode; \
    if ((opcode >> 28) != 14) goto cond; \
    goto *cell->handler; \
} while(0)
#define JUMP() do { lastpc = pc; last = opcode; r15 += 4; if (++cycle == limit) goto stop; goto page; } while (0)
page:
    pc = (r15 - 8) & mask;
    if ((pc >> 10) != pccache) {
        struct mapping *m = rpc_entry(pc,0);
        if (m->tag != rpc_tag(pc)) goto stop;
        pccache = pc >> 10;
        pccache2 = m->base;
    }
    cell = &rpc_ops[rpc_entry(pc,0)-mappings[0]][(pc >> 2) & 255];
    opcode = pccache2[(pc >> 2) & 255];
    if (cell->word != opcode) goto decode;
cond:
    if ((opcode >> 28) == 14 ||
        flaglookup[opcode >> 28][(cpsr == 15 ? r15 : arm.reg[16]) >> 28]) {
        if (!opcode) goto stop; // no handler for the zero-initialized marker
        goto *cell->handler;
    }
    FINISH();

#define EXEC(op,name,value) \
    name##imm: { uint32_t x=arm.reg[cell->rn],y=cell->arg; (void)x; arm.reg[cell->rd]=(value); FINISH(); } \
    name##reg: { uint32_t x=arm.reg[cell->rn],y=arm.reg[cell->rm]; (void)x; arm.reg[cell->rd]=(value); FINISH(); } \
    name##lsl: { uint32_t x=arm.reg[cell->rn],y=arm.reg[cell->rm]<<cell->n; (void)x; arm.reg[cell->rd]=(value); FINISH(); } \
    name##lsr: { uint32_t x=arm.reg[cell->rn],y=arm.reg[cell->rm]>>cell->n; (void)x; arm.reg[cell->rd]=(value); FINISH(); } \
    name##asr: { uint32_t x=arm.reg[cell->rn],y=(int32_t)arm.reg[cell->rm]>>cell->n; (void)x; arm.reg[cell->rd]=(value); FINISH(); } \
    name##ror: { uint32_t x=arm.reg[cell->rn],y=rotate_right32(arm.reg[cell->rm],cell->n); (void)x; arm.reg[cell->rd]=(value); FINISH(); }
    ALU_TYPES(EXEC)
#undef EXEC
#undef ALU_TYPES
zero:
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
    arm.reg[15]=r15;
    arm_flags_logical(arm.reg[cell->rn] & arm_imm_cflag(opcode));
    r15=arm.reg[15];
    FINISH();
cmp:
    arm.reg[15]=r15;
    d=arm.reg[cell->rn]-cell->arg;
    arm_flags_sub(arm.reg[cell->rn],cell->arg,d);
    r15=arm.reg[15];
    FINISH();

#define ACCESS(name,kind,expr) \
name: addr=arm.reg[cell->rn]+cell->arg; p=rpc_scalar(addr,kind); if (!p) goto stop; expr; FINISH()
    ACCESS(ldr,1,arm.reg[cell->rd]=arm_ldr_rotate(*p,addr));
    ACCESS(ldrb,1,arm.reg[cell->rd]=((uint8_t*)p)[addr&3]);
    ACCESS(str,2,*p=arm.reg[cell->rd]);
    ACCESS(strb,2,((uint8_t*)p)[addr&3]=arm.reg[cell->rd]);
#undef ACCESS

    // Small register lists can keep all four register numbers in the cell.
    // IA and DB modes account for stack and forward block transfers.
#define MULTI(addrbase,kind,count) \
    addr = arm.reg[RN] + (addrbase); \
    if ((addr & 1023) > 1024-4*(count)) goto stop; \
    p=rpc_scalar(addr,kind); if (!p) goto stop
#define WRITEBACK() if (opcode & (1u<<21)) arm.reg[RN]+=cell->arg
#define READ(i,r) arm.reg[cell->r]=p[i];
#define WRITE(i,r) p[i]=arm.reg[cell->r];
#define FIRST(op) op(0,rd)
#define SECOND(op) FIRST(op) op(1,rm)
#define THIRD(op) SECOND(op) op(2,n)
#define FOURTH(op) THIRD(op) op(3,rn)
#define TRANSFER(nr,each) \
    load##nr: MULTI((opcode&(1u<<23))?0:cell->arg,1,nr); WRITEBACK(); each(READ) FINISH(); \
    store##nr: MULTI((opcode&(1u<<23))?0:cell->arg,2,nr); each(WRITE) WRITEBACK(); FINISH()
    TRANSFER(1,FIRST);
    TRANSFER(2,SECOND);
    TRANSFER(3,THIRD);
    TRANSFER(4,FOURTH);
#define POP(nr,each) \
    pop##nr: MULTI((opcode&(1u<<23))?0:cell->arg,1,nr); WRITEBACK(); each(READ) \
    r15 = ((p[(nr)-1] + 4)&mask)|(r15&~mask); JUMP()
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
    arm.reg[15]=r15;
    addr=arm.reg[cell->rn];
    wb=addr+cell->arg;
    if (!(opcode & (1u<<23))) addr=wb+((opcode & (1u<<24))?0:4);
    else if (opcode & (1u<<24)) addr+=4;
    if (!rpc_multiple(opcode,addr,wb)) goto stop;
    r15=arm.reg[15];
    JUMP();
    // Retain the remaining v47 operations. Uncommon PSR, device,
    // privilege and shifted forms leave the burst without side effects.
memory: {
        unsigned mode = opcode & 0x01200000;
        uint32_t base = RN == 15 ? r15 & mask : arm.reg[RN];
        uint32_t delta = opcode & 4095;
        if (opcode & (1u<<25)) {
            delta = arm.reg[RM] << ((opcode >> 7) & 31);
        }
        uint32_t wb = (opcode & (1u<<23)) ? base + delta : base - delta;
        uint32_t va = (opcode & (1u<<24)) ? wb : base;
        unsigned load = opcode & (1u<<20), byte = opcode & (1u<<22);
        uint32_t *p = rpc_scalar(va,load ? 1 : 2);
        if (!p) goto stop;
        if (load) {
            d = byte ? ((uint8_t*)p)[va&3] : arm_ldr_rotate(*p,va);
        } else {
            if (byte) ((uint8_t*)p)[va&3] = arm.reg[RD];
            else *p = arm.reg[RD];
        }
        if (mode != 0x01000000) arm.reg[RN] = wb;
        if (load) arm.reg[RD] = d;
        FINISH();
    }

alu_other:
    if (opcode & (1u<<25)) {
        rhs = cell->arg;
    } else {
        rhs = RM == 15 ? r15 : arm.reg[RM];
        if (opcode & 0xfe0) {
            unsigned n = (opcode >> 7) & 31;
            if (!n) goto stop; // LSR/ASR #32 or RRX
            switch ((opcode >> 5) & 3) {
            case 0: rhs <<= n; break;
            case 1: rhs >>= n; break;
            case 2: rhs = (int32_t)rhs >> n; break;
            case 3: rhs = rotate_right32(rhs,n); break;
            }
        }
    }
    lhs = (RN == 15 ? r15 & mask : arm.reg[RN]);
    switch ((opcode >> 20) & 31) {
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
        if (RD == 15) goto stop;
        d = lhs - rhs;
        arm.reg[15] = r15;
        arm_flags_sub(lhs,rhs,d);
        r15 = arm.reg[15];
        if (opcode & (1u<<24)) goto finish;
        break;
    case 9: case 23:
        if (RD == 15) goto stop;
        d = lhs + rhs;
        arm.reg[15] = r15;
        arm_flags_add(lhs,rhs,d);
        r15 = arm.reg[15];
        if (opcode & (1u<<24)) goto finish;
        break;
    // Logical flag writes, including TST and TEQ. Use the core's
    // rotate carry for immediates. Defer shifted registers.
    case 1: case 3: case 17: case 19:
    case 25: case 27: case 29: case 31:
        if (RD == 15 || (!(opcode & (1u<<25)) && (opcode & 0xff0))) goto stop;
        arm.reg[15] = r15;
        if (opcode & (1u<<25)) rhs = arm_imm_cflag(opcode);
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
    void *handler=&&stop;
    cell->word=opcode;
    cell->rn=RN;cell->rd=RD;cell->rm=RM;
    cell->n=(opcode>>7)&31;
    switch ((opcode >> 25) & 7) {
    case 0: case 1: {
        if ((opcode & 0x0ff000f0) == 0x90 && MULRD!=15 && MULRS!=15 && MULRM!=15) {
            cell->n=MULRS;
            handler=MULRD==MULRM ? &&zero : &&mul;
            break;
        }
        if ((opcode & 0x0fff0fff) == 0x01a0000f && RD!=15) { handler=&&getpc; break; }
        if ((opcode & 0x0ffffff0) == 0x01a0f000 && RM!=15) { handler=&&movpc; break; }
        if (!(opcode & (1u<<25)) && (opcode & 0x10)) break;
        handler=&&alu_other;
        if (opcode & (1u<<25)) cell->arg=arm_imm(opcode);
        if (RN==15 || RD==15) break;
        unsigned op=(opcode>>21)&15;
        if (opcode & (1u<<25)) {
            if (opcode & (1u<<20)) {
                if (op==8) handler=&&tst;
                if (op==10) handler=&&cmp;
            } else if (alu[op][0]) handler=alu[op][0];
        } else if (RM!=15 && !(opcode & ((1u<<20)|0x10))) {
            if (alu[op][1] && (cell->n || !(opcode & 0x60)))
                handler=alu[op][(opcode & 0xfe0) ? 2+((opcode>>5)&3) : 1];
        }
        break;
    }
    case 2: case 3:
        if ((opcode & 0x01200000) == 0x00200000 || RD == 15 ||
            (RN == 15 && (opcode & 0x01200000) != 0x01000000)) break;
        if ((opcode & (1u<<25)) && ((opcode & 0x70) || RM == 15)) break;
        handler=&&memory;
        if (!(opcode & (1u<<25)) && (opcode&0x01200000)==0x01000000 && RN!=15 && RD!=15) {
            cell->arg=(opcode&4095)*((opcode&(1u<<23))?1u:-1u);
            handler=loadstore[(opcode>>20&1)|(opcode>>21&2)];
        }
        break;
    case 4:
        if (!(opcode & (1u<<22))) {
            cell->arg=arm_ldm_stm_offset(opcode)*((opcode&(1u<<23))?1u:-1u);
            handler=&&multi;
            unsigned load = opcode>>20&1, regs=opcode & 65535, len=arm_ldm_stm_offset(opcode)/4;
            if (len>0 && len<=4 && RN!=15 && (!(regs&0x8000) || (load && len>1)) &&
                (load || arm.stm_writeback_at_end) &&
                (((opcode>>23)&3)==1 || ((opcode>>23)&3)==2)) {
                handler=(regs&0x8000) ? pop[len-1] : transfer[load][len-1];
                cell->rd = __builtin_ctz(regs); regs&=regs-1;
                if (len>=2) {cell->rm = __builtin_ctz(regs); regs&=regs-1;}
                if (len>=3) {cell->n = __builtin_ctz(regs); regs&=regs-1;}
                if (len>=4) {cell->rn = __builtin_ctz(regs);}
            }
        }
        break;
    case 5:
        cell->arg=(uint32_t)((int32_t)(opcode<<8)>>6)+4;
        handler=(opcode & (1u<<24))?&&bl:&&b;
        break;
    }
    cell->handler=handler;
    goto cond;
}
stop:
    arm.reg[15]=r15;
    if (start!=cycle) {
        rpc_instruction(lastpc,last,cycle-1);
        rpc_batch.accelerated+=cycle-start;
    }
    return cycle;
#undef FINISH
#undef JUMP
}
