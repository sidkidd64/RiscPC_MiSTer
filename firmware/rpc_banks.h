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

// Only MSR CPSR_c, AL, with a live register or rotated immediate.
// Keep the dispatcher on the same side of the privilege boundary. IRQ,
// SVC, abort and undefined share the 32-bit PC and user register aliases.
// A change of width, privilege, FIQ bank or any pending event belongs
// to the complete handler. The caller has already checked arm.event.
static inline int rpc_control32(uint32_t opcode)
{
    _Static_assert(PSR_BITS_VALID==0xf00000dfu, "SA-110 control mask");
    uint32_t rhs;
    if ((opcode&0xfffff000u)==0xe321f000u) rhs=arm_imm(opcode);
    else if ((opcode&0xfffffff0u)==0xe121f000u && RM!=15) rhs=arm.reg[RM];
    else return 0;
    static uint32_t *const banks[32] = {
        [16|IRQ]=arm.irq_reg, [16|SUPERVISOR]=arm.super_reg,
        [16|ABORT]=arm.abort_reg, [16|UNDEFINED]=arm.undef_reg
    };
    unsigned old=arm.mode, mode=rhs&31;
    if (old>=32 || !banks[old] || !banks[mode] || memmode!=1) return 0;
    // Both banks already point usrregs[13..14] at the user shadow.
    // Take the operand before exchanging the two live registers.
    if (mode!=old) {
        if (rpc_batch.reference || usrregs[8]!=arm.reg+8) return 0;
        __builtin_memcpy(arm.user_reg+8,arm.reg+8,5*sizeof(uint32_t));
        __builtin_memcpy(banks[old],arm.reg+13,2*sizeof(uint32_t));
        __builtin_memcpy(arm.reg+13,banks[mode],2*sizeof(uint32_t));
        arm.mode=mode;
    }
    arm.reg[16]=(arm.reg[16]&~0xdfu)|(rhs&0xdfu);
    return 1;
}

// A live SWI can enter SVC32 from either width of USR or SVC. In both
// SVC widths the SP stays live and we only need the shadow of the old
// LR before setting the new link. USR has all seven registers R8..14
// contiguous. No need to load the previous SVC LR only to overwrite it.
static inline int rpc_svc_ready(unsigned old)
{
    return ((old&15)==USER || (old&15)==SUPERVISOR) &&
           !rpc_batch.reference && usrregs[8]==arm.reg+8;
}
static inline void rpc_svc_swap(unsigned old)
{
    if ((old&15)==USER) {
        __builtin_memcpy(arm.user_reg+8,arm.reg+8,7*sizeof(uint32_t));
        arm.reg[13]=arm.super_reg[0];
        usrregs[13]=arm.user_reg+13;
        usrregs[14]=arm.user_reg+14;
    } else {
        __builtin_memcpy(arm.user_reg+8,arm.reg+8,5*sizeof(uint32_t));
        arm.super_reg[0]=arm.reg[13];
        arm.super_reg[1]=arm.reg[14];
    }
    arm.mode=16|SUPERVISOR;
}

// The inverse transition reads the handler's *current* registers. A
// guest can edit the return mode, user bank or saved status at any time.
static inline int rpc_svc_leave(unsigned mode)
{
    if (((mode&15)!=USER && mode!=SUPERVISOR) ||
        rpc_batch.reference || usrregs[8]!=arm.reg+8) return 0;
    __builtin_memcpy(arm.user_reg+8,arm.reg+8,5*sizeof(uint32_t));
    arm.super_reg[0]=arm.reg[13];
    arm.super_reg[1]=arm.reg[14];
    if ((mode&15)==USER) {
        arm.reg[13]=arm.user_reg[13];
        arm.reg[14]=arm.user_reg[14];
        usrregs[13]=arm.reg+13;
        usrregs[14]=arm.reg+14;
    }
    arm.mode=mode;
    return 1;
}

// Called AFTER the standard exception hook. Keep every FPA and OS call
// in the guest. The frequent undefined and SWI vectors enter a known
// 32-bit bank, so R15 need not be converted only to be overwritten.
static inline void rpc_set_vector(unsigned old, unsigned bank, unsigned vector)
{
    const unsigned mode=0x10|bank;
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
}

static inline int rpc_enter_exception(unsigned bank, unsigned vector, unsigned diff)
{
    const unsigned old=arm.mode;
    if (!prog32 || diff!=4 || (bank!=UNDEFINED && bank!=SUPERVISOR)) return 0;
    if (bank==SUPERVISOR && rpc_svc_ready(old)) rpc_svc_swap(old);
    else if (!rpc_swap_banks(old,0x10|bank)) return 0;
    rpc_set_vector(old,bank,vector);
    return 1;
}

// MOVS pc,Rm or LDM^ in a 32-bit handler. Read the actual saved PSR
// and target before switching banks, including edits made by the guest.
static inline int rpc_leave_exception(uint32_t dest)
{
    const unsigned old=arm.mode;
    if (old!=(0x10|UNDEFINED) && old!=(0x10|SUPERVISOR)) return 0;
    uint32_t psr=arm.spsr[old&15], mode=psr&31;
    uint32_t next=((dest+4)&~3u)|(arm.reg[15]&3);
    if (mode==old) {
        // An in-bank return restores the saved CPSR without touching
        // inactive register shadows or changing any user aliases.
        arm.reg[16]=psr;
        arm.reg[15]=next;
        return 1;
    }
    if ((mode>3 && mode<16) ||
        (!(old==(16|SUPERVISOR) && rpc_svc_leave(mode)) && !rpc_swap_banks(old,mode)))
        return 0;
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
