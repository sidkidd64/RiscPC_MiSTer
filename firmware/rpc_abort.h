// SPDX-License-Identifier: GPL-2.0-only
// Only the fault path. RPCEmu's ARMv4 halfword helpers read a whole word,
// then check event bit 6 before committing either Rd or a base update.
// arm_exec consumes that bit immediately, before interrupt dispatch, and
// enters the guest's data-abort vector with the faulting PC + 8 in LR_abt.
// Never guess how to unwind a partial transfer or a nested fault.
static struct {
    unsigned pending, deliveries, burst;
    uint32_t pc, far, ttbr;
    unsigned long long first;
} rpc_abort;

static __attribute__((cold,noinline)) int rpc_half_abort(uint32_t aligned,
        uint32_t l1,uint32_t l2)
{
    uint32_t opcode=last_op;
    if (!prog32 || !arm.arch_v4 || sysreg[0]!=0x4401a102 ||
        (arm.mode&15)==ABORT || rpc_abort.pending || (arm.event&0x40) ||
        !rpc_batch.done || PC!=current || memmode!=!!ARM_MODE_PRIV(arm.mode) ||
        (opcode&0x0f3000b0)!=0x011000b0 || opcode>>28==15 || RN==15 || RD==15)
        return 0;
    // LDRH or LDRSH, pre-indexed, no writeback. Preserve the byte
    // address in FAR even when the fault came from the upper half.
    uint32_t offset;
    if (opcode&(1u<<22)) offset=((opcode>>4)&240u)|(opcode&15);
    else {
        if ((opcode&0xf00) || RM==15) return 0;
        offset=arm.reg[RM];
    }
    uint32_t addr=arm.reg[RN]+((opcode&(1u<<23)) ? offset : -offset);
    if ((addr&~3u)!=aligned) return 0;
    // Fail closed on a broken vector or repeated unresolved retries.
    // Count only faults, never instrument a successful access.
    if (!rpc_abort.burst || steps-rpc_abort.first>=65536 ||
        rpc_abort.pc!=current || rpc_abort.far!=addr || rpc_abort.ttbr!=sysreg[2]) {
        rpc_abort.pc=current;
        rpc_abort.far=addr;
        rpc_abort.ttbr=sysreg[2];
        rpc_abort.first=steps;
        rpc_abort.burst=0;
    }
    if (++rpc_abort.burst>16) stop("data abort loop",addr);
    sysreg[6]=addr;
    arm.event|=0x40;
    rpc_abort.pending=1;
    if (rpc_abort.deliveries<12 || !(rpc_abort.deliveries&1023))
        fprintf(stderr,"Data abort vector=00000010 pc=%08x op=%08x mode=%02x "
                "base=%08x offset=%08x far=%08x fsr=%02x ttbr=%08x "
                "L1=%08x L2=%08x steps=%llu\n",
                current,opcode,arm.mode,arm.reg[RN],offset,addr,sysreg[5],
                sysreg[2],l1,l2,steps);
    return 1;
}
