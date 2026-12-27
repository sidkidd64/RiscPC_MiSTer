// SPDX-License-Identifier: GPL-2.0-only
// One native dispatcher frame may now span exception entry, a live
// vector stub, and exception return. Never link to an address observed
// before the bank change. Keep rpc_burst's full decoder as fallback.
#if defined(RPC_V83) && !defined(RPC_NO_VECTOR83)
#define RPC_VECTOR83 1
// A nonzero result counts ALL non-emitted guest words completed here.
// The caller validated the live instruction, its predicate and budget.
// It also excluded pending interrupts, stores, memory and MMIO tails.
static __attribute__((noinline,hot,section("rpc_dispatch"))) unsigned
rpc_bridge83(uint32_t opcode,unsigned cycle)
{
    uint32_t pc=PC;
    if ((opcode&0x0f000000u)==0x0f000000u) {
        unsigned old=arm.mode;
        if (!prog32 || !rpc_svc_ready(old)) return 0;
        ++rpc_batch.direct_calls;
        rpc_instruction(pc,opcode,cycle);
        if (rpc_midi_direct88(opcode)) {
            arm.reg[15]+=4;
            return 1;
        }
        rpc_swi_prepare(opcode);
        rpc_svc_swap(old);
        rpc_set_vector(old,SUPERVISOR,0x0c);
        arm.reg[15]+=4;
        // Tracing can be armed by the SWI observer itself. No lookahead
        // or vector fetch is allowed in that case, even with ample budget.
        if (cycle+1>=rpc_batch.boundary || rpc_batch.trace || arm.event) return 1;
        const struct mapping *m=mappings[0];
        if (m->tag!=rpc_tag(0)) return 1;
        uint32_t vector=m->base[2];
        if ((vector&0xfffff003u)!=0xe59ff000u) return 1;
        uint32_t literal=16+(vector&4095);
        const struct mapping *data=rpc_entry(literal,1);
        if (data->tag!=rpc_tag(literal)) return 1;
        uint32_t target=data->base[(literal>>2)&255];
        rpc_instruction(8,vector,cycle+1);
        arm.reg[15]=((target+4)&arm.r15_mask)+4;
        ++rpc_batch.vector83;
        return 2;
    }
    if ((opcode&0x0ffffff0u)==0x01b0f000u && RM!=15) {
        unsigned old=arm.mode;
        if (old!=(16|SUPERVISOR) && old!=(16|UNDEFINED)) return 0;
        uint32_t dest=arm.reg[RM];
        rpc_instruction(pc,opcode,cycle);
        if (!rpc_leave_exception(dest)) arm_write_r15(opcode,dest);
        ++rpc_batch.direct_returns;
        arm.reg[15]+=4;
        ++rpc_batch.resume83;
        return 1;
    }
    // Only the simple AL PSR tails. Shifted operands, LDM^, failed
    // predicates and unusual encodings still use the full handler.
    if ((opcode>>28)!=14 || !rpc_psr_tail(opcode) ||
        (!(opcode&(1u<<25)) && (opcode&0xff0))) return 0;
    rpc_instruction(pc,opcode,cycle);
    uint32_t rhs=(opcode&(1u<<25)) ? arm_imm(opcode) : arm.reg[RM];
    if (opcode&(1u<<20)) {
        uint32_t lhs=GETADDR(RN);
        switch ((opcode>>21)&3) {
        case 0: rhs=lhs&rhs; break;
        case 1: rhs=lhs^rhs; break;
        case 2: rhs=lhs-rhs; break;
        default: rhs=lhs+rhs; break;
        }
        arm_compare_rd15(opcode,rhs);
    } else if (opcode&(1u<<22)) arm_write_spsr(opcode,rhs);
    else arm_write_cpsr(opcode,rhs);
    ++rpc_batch.direct_psr;
    ++rpc_batch.status83;
    arm.reg[15]+=4;
    return 1;
}
#endif
