// SPDX-License-Identifier: GPL-2.0-only
// A 17-word loop moves each bank switch across both sides of the
// 200-instruction boundary. Compare inactive banks and USR aliases too.
#define main firmware_main
#include "icebird.c"
#undef main

enum { BANKED, IMMEDIATE, PREDICATED, HELD_IRQ, WINDOWS=68 };
static struct control_state {
    ARMState cpu;
    uint32_t *aliases[16];
    unsigned pc,op,priv,flags;
} oracle[WINDOWS];

static void control_trial(unsigned src,unsigned dst,unsigned kind,unsigned base)
{
    const unsigned held=kind==HELD_IRQ;
    uint32_t code[]={
        0xe2800001,0xe0288000, // ADD r0,r0,#1, EOR r8,r8,r0
        0xe28ddc01,0xe02cc008, // ADD sp,sp,#256, EOR r12,r12,r8
        0xe3100001,0xe121f00d, // TST r0,#1, MSR CPSR_c,sp
        0xe10f1000,0xe14f2000, // MRS r1,CPSR, MRS r2,SPSR
        0xe28eec01,0xe089900d, // ADD lr,lr,#256, ADD r9,r9,sp
        0xe02aa00e,0xe168f008, // EOR r10,r10,lr, MSR SPSR_f,r8
        0xe023300a,0xe121f00e, // EOR r3,r3,r10, MSR CPSR_c,lr
        0xe14f4000,0xe0a55004, // MRS r4,SPSR, ADC r5,r5,r4
        0xeaffffee             // B start
    };
    if (kind==IMMEDIATE) {
        code[5]=0xe321f0d0|dst;
        code[13]=0xe321f090|src;
    }
    if (kind==PREDICATED) code[5]=0x0121f00d; // MSREQ on alternate laps
    memcpy(image+base/4,code,sizeof code);
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(16|dst);
        for (unsigned i=8;i<13;i++) arm.reg[i]=0x65430000u+i;
        arm.reg[13]=0x34560000u|0xd0|dst;
        arm.reg[14]=0xbadc0000u|0x90|src;
        updatemode(16|src);
        for (unsigned i=8;i<13;i++) arm.reg[i]=0x12340000u+i;
        // Only the low byte of SP/LR controls the mode. Their high
        // bytes change on each lap and must survive the bank switch.
        arm.reg[13]=0x43210000u|0xd0|dst;
        arm.reg[14]=0xa9870000u|0x90|src;
        arm.reg[15]=base+8;
        arm.reg[16]=0x200000d0|src;
        for (unsigned i=0;i<16;i++) arm.spsr[i]=(i<<28)|0xd0|i;
        bank_a.mask=bank_a.status=held ? 0x20 : 0;
        bank_b.mask=bank_f.mask=0;
        sync_lines();
        unsigned entries=irq_entries,native=rpc_batch.translated;
        for (unsigned j=0;j<WINDOWS;j++) {
            unsigned long long before=steps;
            unsigned n=(j+1)*200,phase=n%17;
            unsigned changed=phase>=6 && phase<14 && src!=USER &&
                (kind!=PREDICATED || ((n/17)&1));
            if (arm_exec()!=200 || steps-before!=200 || irq_entries!=entries ||
                arm.event!=held || arm.mode!=(16|(changed ? dst : src)) ||
                PC!=base+phase*4 || current!=base+((n-1)%17)*4 ||
                last_op!=code[(n-1)%17])
                fatal("Control boundary src=%u dst=%u kind=%u fast=%u j=%u mode=%x PC=%x\n",
                      src,dst,kind,fast,j,arm.mode,PC);
            struct control_state now;
            memset(&now,0,sizeof now);
            memcpy(&now.cpu,&arm,sizeof arm);
            memcpy(now.aliases,usrregs,sizeof now.aliases);
            now.pc=current; now.op=last_op; now.priv=memmode; now.flags=cpsr;
            if (!fast) memcpy(oracle+j,&now,sizeof now);
            else if (memcmp(oracle+j,&now,sizeof now))
                fatal("Control mismatch src=%u dst=%u kind=%u j=%u pc=%08x psr=%08x/%08x\n",
                      src,dst,kind,j,current,arm.reg[16],oracle[j].cpu.reg[16]);
        }
        if (arm.reg[0]!=800 || (!fast && rpc_batch.translated!=native))
            fatal("Control loop count or reference mismatch\n");
    }
    bank_a.mask=bank_a.status=0;
    sync_lines();
}

int main(void)
{
    image=calloc(1,ROM_WINDOW);
    main_ram=calloc(1,128*MIB);
    video=calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=1;
    rpc_batch.trace=0;
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    const unsigned modes[]={IRQ,SUPERVISOR,ABORT,UNDEFINED};
    unsigned runs=0;
    for (unsigned kind=BANKED;kind<=HELD_IRQ;kind++) {
        for (unsigned i=0;i<4;i++)
            for (unsigned j=0;j<4;j++) if (i!=j)
                control_trial(modes[i],modes[j],kind,0x1000+runs++*1024);
        control_trial(USER,SUPERVISOR,kind,0x1000+runs++*1024);
        control_trial(SYSTEM,IRQ,kind,0x1000+runs++*1024);
        control_trial(FIQ,ABORT,kind,0x1000+runs++*1024);
    }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_CONTROL_HANDOFF)
    if (!rpc_batch.direct_control) fatal("Missing direct control handoffs\n");
    printf("Direct control handoffs=%u\n",rpc_batch.direct_control);
#endif
    printf("PASS: %u paired control windows, CPSR_c bank switches, SP/LR, user aliases and held IRQ\n",
           runs*WINDOWS);
    free(image); free(main_ram); free(video);
    return 0;
}
