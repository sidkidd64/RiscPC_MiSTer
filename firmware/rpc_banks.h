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

// Called AFTER the standard exception hook. Keep every FPA and OS call
// in the guest. The frequent undefined and SWI vectors enter a known
// 32-bit bank, so R15 need not be converted only to be overwritten.
static inline int rpc_enter_exception(unsigned bank, unsigned vector, unsigned diff)
{
    const unsigned old=arm.mode, mode=0x10|bank;
    if (!prog32 || diff!=4 || (bank!=UNDEFINED && bank!=SUPERVISOR) ||
        !rpc_swap_banks(old,mode)) return 0;
    uint32_t psr=arm.reg[16], link=arm.reg[15]-4;
    if (!ARM_MODE_32(old)) {
        // Link can borrow into the interrupt mask at the 26-bit edge.
        // Match RPCEmu by deriving NZCVIF from the unmodified PC.
        psr=(arm.reg[15]&0xf0000003u) | ((arm.reg[15]>>20)&0xc0);
        link &= 0x03fffffc;
        arm.mmask=31;
        arm.r15_mask=0xfffffffcu;
        cpsr=16;
        pcpsr=arm.reg+16;
    }
    arm.spsr[bank]=psr;
    arm.reg[14]=link;
    arm.reg[16]=(psr&~31u)|mode|0x80;
    arm.reg[15]=vector;
    mem_set_privilege(1);
    return 1;
}

// MOVS pc,Rm or LDM^ in a 32-bit handler. Read the actual saved PSR
// and target before switching banks, including edits made by the guest.
static inline int rpc_leave_exception(uint32_t dest)
{
    const unsigned old=arm.mode;
    if (old!=(0x10|UNDEFINED) && old!=(0x10|SUPERVISOR)) return 0;
    uint32_t psr=arm.spsr[old&15], mode=psr&31;
    if (mode==old || (mode>3 && mode<16) || !rpc_swap_banks(old,mode)) return 0;
    uint32_t next=((dest+4)&~3u)|(arm.reg[15]&3);
    if (!ARM_MODE_32(mode)) {
        arm.mmask=3;
        arm.r15_mask=0x03fffffc;
        cpsr=15;
        pcpsr=arm.reg+15;
        next=(next&0x03fffffc)|(psr&0xf0000003u)|((psr&0xc0)<<20);
    }
    arm.reg[16]=psr;
    arm.reg[15]=next;
    mem_set_privilege(!!ARM_MODE_PRIV(mode));
    return 1;
}
