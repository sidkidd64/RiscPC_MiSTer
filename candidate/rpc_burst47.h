// SPDX-License-Identifier: GPL-2.0-only
// Included once by the live RPCEmu interpreter. Group ordinary instructions
// between timer/trace boundaries. No translated code, device calls, cached
// opcodes or asynchronous guest state changes in this loop. Each fetch still
// reads the original word, even if a preceding store just changed it.
//
// Only mappings with the current AP grant can be used. Uncached addresses,
// mode changes, PSR restores, IRQs and unusual encodings all fall through
// BEFORE changing state, so the full decoder sees the exact instruction.
static __attribute__((noinline,hot)) unsigned rpc_burst47(unsigned cycle)
{
    const unsigned limit = rpc_batch.boundary;
    uint32_t last = 0, lastpc = 0;
    unsigned start = cycle;
    const uint32_t mask = arm.r15_mask;
    // R15 carries both the PSR and PC in 26-bit mode. Synchronise it
    // around the original flag/multiple helpers and on every exit.
    uint32_t r15 = arm.reg[15];
    do {
        uint32_t pc = (r15-8) & mask;
        if ((pc >> 10) != pccache) {
            struct mapping *m = rpc_entry(pc,0);
            if (m->tag != rpc_tag(pc)) break;
            pccache = pc >> 10;
            pccache2 = m->base;
        }
        uint32_t opcode = pccache2[(pc >> 2) & 255];
        if ((opcode >> 28) != 14 && !flaglookup[opcode >> 28][(cpsr == 15 ? r15 : arm.reg[16]) >> 28])
            goto next;
        uint32_t lhs, rhs, d;
        switch ((opcode >> 25) & 7) {
        case 0:
        case 1:
            if (opcode & (1u<<25)) {
                rhs = arm_imm(opcode);
            } else {
                if (opcode & 0x10) {
                    // Plain MUL, including the SA-110 Rd == Rm case.
                    if ((opcode & 0x0ff000f0) != 0x90 || MULRD == 15 || MULRM == 15 || MULRS == 15) goto stop;
                    arm.reg[MULRD] = MULRD == MULRM ? 0 : arm.reg[MULRM]*arm.reg[MULRS];
                    goto next;
                }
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
                if (opcode & (1u<<24)) goto next;
                break;
            case 9: case 23:
                if (RD == 15) goto stop;
                d = lhs + rhs;
                arm.reg[15] = r15;
                arm_flags_add(lhs,rhs,d);
                r15 = arm.reg[15];
                if (opcode & (1u<<24)) goto next;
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
                if ((opcode & 0x01800000) == 0x01000000) goto next;
                break;
            default: goto stop;
            }
            if (RD == 15) r15 = ((d + 4) & mask) | (r15 & ~mask);
            else arm.reg[RD] = d;
            break;
        case 2: case 3: {
            // Ordinary immediate and scaled register transfers. Delegate
            // user-bank accesses, PC writeback and unusual shift modes.
            unsigned mode = opcode & 0x01200000;
            if (mode == 0x00200000 || (RN == 15 && mode != 0x01000000) || RD == 15)
                goto stop;
            uint32_t base = RN == 15 ? r15 & mask : arm.reg[RN];
            uint32_t delta = opcode & 4095;
            if (opcode & (1u<<25)) {
                if ((opcode & 0x70) || RM == 15) goto stop;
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
            break;
        }
        case 4: {
            if (opcode & (1u<<22)) goto stop; // never change mode or register bank
            arm.reg[15] = r15;
            uint32_t addr = arm.reg[RN], span = arm_ldm_stm_offset(opcode);
            uint32_t wb;
            if (opcode & (1u<<23)) {
                wb = addr + span;
                if (opcode & (1u<<24)) addr += 4;
            } else {
                wb = addr - span;
                addr = wb + ((opcode & (1u<<24)) ? 0 : 4);
            }
            if (!rpc_multiple(opcode,addr,wb)) goto stop;
            r15 = arm.reg[15];
            break;
        }
        case 5:
            if (opcode & (1u<<24)) arm.reg[14] = r15 - 4;
            d = (uint32_t)((int32_t)(opcode << 8) >> 6);
            r15 = ((r15 + d + 4) & mask) | (r15 & ~mask);
            break;
        default: goto stop;
        }
next:
        lastpc = pc;
        last = opcode;
        r15 += 4;
    } while (++cycle < limit);
stop:
    arm.reg[15] = r15;
    // The full interpreter may fault on its next fetch. Publish the exact
    // preceding opcode and number of steps before handing control back.
    if (cycle != start) {
        rpc_instruction(lastpc,last,cycle-1);
        rpc_batch.accelerated += cycle - start;
    }
    return cycle;
}
