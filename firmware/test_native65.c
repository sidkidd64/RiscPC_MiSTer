// SPDX-License-Identifier: GPL-2.0-only
// MSR CPSR with c selected. The operands and privilege can change on
// every entry to a warm translation. Exercise the exact state at each
// cut in a 13-word loop, including the byte just before a mode switch.
#define main firmware_main
#include "icebird.c"
#undef main

enum { STEADY, HELD, WIDTH, UNMASK, LOOPS=26 };
struct msr_sample {
    ARMState cpu;
    uint32_t *usr[16];
    unsigned pc,op,priv,flags,irqs;
};
static unsigned cases;

static unsigned msr_trial(unsigned pc,unsigned mode,unsigned kind,unsigned seed)
{
    struct msr_sample ref[LOOPS];
    unsigned snapshots=kind==UNMASK ? 1 : LOOPS;
    unsigned covered=0;
    for (unsigned fast=0;fast<2;++fast) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned r=0;r<15;r++) arm.reg[r]=(r+seed)*0x31415927u;
        arm.reg[15]=(pc+8)|(mode&16 ? 0 : (0x0c000000 | mode));
        // 26-bit user MSR must preserve both live I/F bits, even when
        // they do not agree with the stale CPSR shadow. Preserve T too.
        arm.reg[16]=(mode&16 ? 0x400000e0 : 0xb0000020)|mode;
        bank_a.mask=bank_a.status=kind==HELD || kind==UNMASK ? 0x20 : 0;
        bank_b.mask=bank_f.mask=0;
        sync_lines();
        unsigned irqs=irq_entries,native=rpc_batch.translated;
        for (unsigned i=0;i<snapshots;i++) {
            // Different NZCV and I/F pairs. Use the same body while
            // changing the live bank and source MSR field masks.
            unsigned m=kind==WIDTH ? (mode^16) : mode;
            arm.reg[6]=((seed+i)<<28)|((i&3)<<6)|m;
            arm.reg[7]=((seed-i)<<28)|((3-(i&3))<<6)|mode;
            if (kind==HELD) { arm.reg[6]|=128; arm.reg[7]|=128; }
            if (kind==UNMASK) arm.reg[6]&=~128u;
            unsigned long long prior=steps;
            if (arm_exec()!=200 || steps-prior!=200 || irq_entries-irqs!=(kind==UNMASK))
                fatal("MSR timing mode=%x kind=%u slice=%u\n",mode,kind,i);
            struct msr_sample now;
            memset(&now,0,sizeof now);
            memcpy(&now.cpu,&arm,sizeof arm);
            memcpy(now.usr,usrregs,sizeof now.usr);
            now.pc=current; now.op=last_op; now.priv=memmode;
            now.flags=cpsr; now.irqs=irq_entries-irqs;
            if (!fast) memcpy(ref+i,&now,sizeof now);
            else if (memcmp(ref+i,&now,sizeof now))
                fatal("MSR mismatch mode=%x kind=%u slice=%u pc=%08x/%08x op=%08x/%08x r15=%08x/%08x r16=%08x/%08x\n",
                    mode,kind,i,current,ref[i].pc,last_op,ref[i].op,arm.reg[15],
                    ref[i].cpu.reg[15],arm.reg[16],ref[i].cpu.reg[16]);
        }
        if (!fast && rpc_batch.translated!=native) fatal("Native reference\n");
        if (fast) covered=rpc_batch.translated-native;
    }
    bank_a.mask=bank_a.status=0;
    sync_lines();
    cases+=snapshots;
    return covered;
}

// Pick nonadjacent user registers across both bank boundaries. The
// register offset must not be inferred from its position in memory.
static void sparse_trial(unsigned mode)
{
    enum { addr=0x30000, off=2*MIB, n=40 };
    const uint32_t program[]={
        0xe2800001,0xe966d501, // ADD and STMDB r6!,{r0,r8,r10,r12,r14,pc}^
        0xe2899001,0xe28aa004,
        0xe8f65501,0xe2866004, // LDMIA r6!,{r0,r8,r10,r12,r14}^ and fix r6
        0xe8d54a00,0xe023300c, // LDMIA r5,{r9,r11,r14}^ and EOR
        0xe2844001,0xeafffff5
    };
    struct sample {
        ARMState cpu;
        uint32_t *usr[16];
        uint32_t pc,op,priv,words[6];
    } ref[n];
    memcpy(image+addr/4,program,sizeof program);
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(16|USER);
        for (unsigned r=0;r<15;r++) arm.reg[r]=0xf0012345u*(r+7);
        updatemode(mode);
        for (unsigned r=0;r<15;r++) arm.reg[r]=0x62624521u*(r+1);
        arm.reg[0]=arm.reg[4]=0;
        arm.reg[5]=RAM+off+256;
        arm.reg[6]=RAM+off+1024;
        arm.reg[15]=(addr+8)|(mode&16 ? 0 : (0x0c000000|mode));
        arm.reg[16]=0xc0|mode;
        memset(main_ram+off/4+250,0xa5,24);
        invalidate_mappings();
        unsigned native=rpc_batch.translated;
        for (unsigned i=0;i<n;i++) {
            for (unsigned r=0;r<3;r++) main_ram[off/4+64+r]=0xfeed0000u+17*i+r;
            if (arm_exec()!=200 || arm.event || arm.mode!=mode || PC!=addr ||
                arm.reg[6]!=RAM+off+1024 || arm.reg[0]!=20*(i+1))
                fatal("Sparse transfer state mode=%x window=%u\n",mode,i);
            struct sample now;
            memset(&now,0,sizeof now);
            memcpy(&now.cpu,&arm,sizeof arm);
            memcpy(now.usr,usrregs,sizeof now.usr);
            now.pc=current; now.op=last_op; now.priv=memmode;
            memcpy(now.words,main_ram+off/4+250,sizeof now.words);
            if (!fast) memcpy(ref+i,&now,sizeof now);
            else if (memcmp(ref+i,&now,sizeof now))
                fatal("Sparse transfer mismatch mode=%x window=%u\n",mode,i);
        }
        if (!fast && rpc_batch.translated!=native) fatal("Native reference\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_USER_MULTI)
        if (fast && rpc_batch.translated-native<n*150)
            fatal("Missing sparse native transfers mode=%x\n",mode);
#endif
    }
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
    image[6]=0xeafffffe; // IRQ vector
    const unsigned modes[]={USER,FIQ,IRQ,SUPERVISOR,16|USER,16|FIQ,16|IRQ,
                             16|SUPERVISOR,16|ABORT,16|UNDEFINED,16|SYSTEM};
    unsigned active=0,windows=0;
    for (unsigned k=0;k<sizeof modes/sizeof *modes;++k) {
        unsigned mode=modes[k];
        unsigned addr=0x1000+k*1024;
        const uint32_t program[]={
            0xe129f006,0xe2a11001, // MSR CPSR_fc,r6 and ADC
            0xe10f2000,0xe3100001, // MRS and TST
            0x1121f007,0xe10f3000, // MSRNE CPSR_c,r7 and MRS
            0xe12ff007,0xe2a44001, // MSR CPSR_fsxc,r7 and ADC
            0xe321f0c0|mode,       // MSR CPSR_c,#(mode|0xc0)
            0xe10f5000,0xe2800001, // MRS and ADD
            0xe329f102|(mode<<2),  // MSR CPSR_fc,#(0x80000000|mode) via ROR #2
            0xeafffff2             // B loop
        };
        memcpy(image+addr/4,program,sizeof program);
        for (unsigned t=0;t<4;t++) {
            active+=msr_trial(addr,mode,STEADY,t*5);
            windows+=LOOPS;
        }
        if (mode==SUPERVISOR || mode==(16|SUPERVISOR)) {
            msr_trial(addr,mode,WIDTH,7);
            msr_trial(addr,mode,UNMASK,2);
        }
        unsigned masked=addr+0x4000;
        memcpy(image+masked/4,program,sizeof program);
        image[masked/4+11]=0xe329f080|mode; // keep IRQ masked
        msr_trial(masked,mode,HELD,2);
    }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_NATIVE_CONTROL)
    if (active<windows*180u) fatal("MSR coverage too low native=%u windows=%u\n",active,windows);
#endif
    printf("PASS: %u paired MSR windows, control and flags, 11 banks, width changes, IRQ mask and unmask, steady native=%u/%u\n",
           cases,active,windows*200u);
    for (unsigned k=0;k<sizeof modes/sizeof *modes;++k) sparse_trial(modes[k]);
    puts("PASS: 440 paired sparse register windows across 11 banks");
    free(image); free(main_ram); free(video);
    return 0;
}
