// SPDX-License-Identifier: GPL-2.0-only
// In the live interpreter only. The original code after this hook still
// performs the full 26/32-bit PSR conversion and privilege transition.
static inline int rpc_swap_banks(unsigned om, unsigned m)
{
    // Only the FIQ bank changes R8..R12. Leave FIQ, reserved modes and
    // initial pointer setup to the complete implementation. After reset
    // the previous mode may have been FIQ despite arm.mode being zero.
    static uint32_t *const pair[16] = {
        [USER]=arm.user_reg+13, [SYSTEM]=arm.user_reg+13,
        [IRQ]=arm.irq_reg, [SUPERVISOR]=arm.super_reg,
        [ABORT]=arm.abort_reg, [UNDEFINED]=arm.undef_reg
    };
    uint32_t *save=pair[om&15], *restore=pair[m&15];
    if (rpc_batch.reference || !save || !restore || usrregs[8]!=arm.reg+8) return 0;
    // Keep even the inactive shadow values identical to RPCEmu.
    __builtin_memcpy(arm.user_reg+8,arm.reg+8,5*sizeof(uint32_t));
    save[0]=arm.reg[13];
    save[1]=arm.reg[14];
    arm.reg[13]=restore[0];
    arm.reg[14]=restore[1];
    if (restore==arm.user_reg+13) {
        usrregs[13]=arm.reg+13;
        usrregs[14]=arm.reg+14;
    } else {
        usrregs[13]=arm.user_reg+13;
        usrregs[14]=arm.user_reg+14;
    }
    arm.mode=m;
    return 1;
}
