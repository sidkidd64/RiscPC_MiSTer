// SPDX-License-Identifier: GPL-2.0-only
// This SA-110 has no CP8. The guest can install an Undefined handler
// before probing for it. Let exception() deliver the instruction to
// that handler without emulating a result or advancing the guest PC.
static struct {
    uint32_t pc, ttbr;
    unsigned deliveries, burst;
    unsigned long long first;
} rpc_cp8_87;

static __attribute__((cold,noinline)) int rpc_cp8_probe87(void)
{
    // MRC p8,0,Rd,c0,c0,0 only, with an ordinary destination register.
    // The ARM dispatcher has already checked the condition and fetched
    // this exact opcode. A diagnostic entry with a stale PC must fail.
    if ((last_op & 0x0fff0fffu)!=0x0e100810u || (last_op>>28)==15 ||
        ((last_op>>12)&15)==15 || !prog32 || !arm.arch_v4 ||
        sysreg[0]!=0x4401a102u || !rpc_batch.done || PC!=current ||
        current<0x20 || ((arm.mode&15)!=USER && (arm.mode&15)!=SUPERVISOR) ||
        memmode!=!!ARM_MODE_PRIV(arm.mode) || (arm.event&0x40) || rpc_abort.pending)
        return 0;
    // A guest handler that returns to the failed instruction indefinitely
    // must not turn a single unsupported instruction into a silent hang.
    if (!rpc_cp8_87.burst || steps-rpc_cp8_87.first>=4096 ||
        rpc_cp8_87.pc!=current || rpc_cp8_87.ttbr!=sysreg[2]) {
        rpc_cp8_87.first=steps;
        rpc_cp8_87.pc=current;
        rpc_cp8_87.ttbr=sysreg[2];
        rpc_cp8_87.burst=0;
    }
    if (++rpc_cp8_87.burst>16) stop("CP8 probe loop",last_op);
    if (++rpc_cp8_87.deliveries<=12)
        fprintf(stderr,"CP8 probe vector=00000004 op=%08x pc=%08x mode=%02x steps=%llu\n",
                last_op,current,arm.mode,steps);
    return 1;
}
