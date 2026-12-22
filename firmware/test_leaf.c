// SPDX-License-Identifier: GPL-2.0-only
// Differential checks for native BL/return traces, conditional returns,
// long forward joins and PC-relative reads from a separate 1 KiB grant.
#define main firmware_main
#include "icebird.c"
#undef main

enum { BASE=0x02100000, N=256 };
static struct leaf_state {
    uint32_t regs[17],pc,op;
} reference[N];

static void leaf(unsigned mode,unsigned variant)
{
    uint32_t start=BASE+0x1000*variant;
    uint32_t program[]={
        0xe59f47f9, // LDR r4,[pc,#0x7f9] from start+0x801 (rotate)
        0xe5df57f6, // LDRB r5,[pc,#0x7f6] from start+0x802
        0xeb00000c, // BL word 16
        0xe021100e, // EOR r1,r1,lr
        0xe2800001, // ADD r0,r0,#1
        0xe3100001, // TST r0,#1
        0x0a000005, // BEQ word 13
        0xe0822004, // ADD r2,r2,r4
        0xe2911001, // ADDS r1,r1,#1
        0xe023300f, // EOR r3,r3,pc
        0xe0a11003, // ADC r1,r1,r3
        0xe0a22005, // ADC r2,r2,r5
        0xe0922004, // ADDS r2,r2,r4
        0xe0a33001, // ADC r3,r3,r1
        0xeafffff0, // B word 0
        [16]=0xe3100001, // TST r0,#1
        0x01a0f00e, // MOVEQ pc,lr
        0xe0933004, // ADDS r3,r3,r4
        0xe1a0f00e, // MOV pc,lr
        [24]=0xe2866001, // ADD r6,r6,#1
        0xeaffffe9 // B word 4
    };
    switch (variant) {
    case 1: program[17]=0x01a0e009; break; // MOVEQ lr,r9
    case 2:
        program[17]=0xe59a1000; // LDR r1,[r10]
        program[18]=0xe59ae004; // LDR lr,[r10,#4] as second half of a pair
        break;
    case 3: program[17]=0xe89a4002; break; // LDMIA r10,{r1,lr}
    case 4:
        // Two paths reach word 6 at the same trace index, but only
        // one of them executes the BL. A join must forget the known LR.
        program[0]=0xe1a0e009; // MOV lr,r9
        program[1]=0xe3100001; // TST r0,#1
        program[2]=0x0a000002; // BEQ word 6
        program[3]=0xeb00000b; // BL word 16
        program[4]=0xe2811001; // ADD r1,r1,#1
        program[5]=0xea000002; // B word 9
        program[16]=0xe2822001; // ADD r2,r2,#1
        program[17]=0xeafffff3; // B word 6
        program[6]=0xe1a0f00e; // MOV pc,lr to word 4 or 24
        program[9]=0xe2800001; // ADD r0,r0,#1
        program[25]=0xeaffffee; // B word 9
        break;
    case 5: program[17]=0x059ff7b8; break; // LDREQ pc,[pc,#0x7b8] to word 24
    case 6: program[17]=0x089a8002; break; // LDMEQIA r10,{r1,pc}
    }
    memcpy(main_ram+(MIB+start-BASE)/4,program,sizeof program);
    for (unsigned run=0;run<2;++run) {
        cp15_write(0xee080f17,0);
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned i=0;i<15;i++) arm.reg[i]=0;
        arm.reg[9]=start+24*4;
        arm.reg[10]=start+0x800;
        arm.reg[15]=start+8;
        arm.reg[cpsr]|=(mode&16 ? 0x300000c0 : 0x3c000000)|mode;
        rpc_batch.reference=!run;
        unsigned before=rpc_batch.translated;
        rpc_write32(start+0x804,arm.reg[9]);
        for (unsigned i=0;i<N;i++) {
            // Change the literal without changing code, and evict just
            // the read grant while the instruction grant remains valid.
            if (!(i%5)) rpc_write32(start+0x800,0x76543210u+i*0x10309u);
            if (!(i%7)) rpc_entry(start+0x800,1)->tag=0;
            if (arm_exec()!=200 || arm.event || arm.mode!=mode)
                fatal("Leaf boundary mode=%x variant=%u window=%u\n",mode,variant,i);
            struct leaf_state now={.pc=current,.op=last_op};
            memcpy(now.regs,arm.reg,sizeof now.regs);
            if (!run) reference[i]=now;
            else if (memcmp(reference+i,&now,sizeof now))
                fatal("Leaf mismatch mode=%x variant=%u window=%u PC=%08x expected=%08x\n",
                      mode,variant,i,current,reference[i].pc);
        }
        if (!arm.reg[0] || (!variant && arm.reg[6]) || (variant && !arm.reg[6]))
            fatal("Leaf test did not cover return variant %u\n",variant);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        if (run && rpc_batch.translated-before<20000)
            fatal("Insufficient native coverage mode=%x variant=%u\n",mode,variant);
#else
        (void)before;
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
    arm_reset(CPUModel_SA110);
    rpc_batch.trace=0;
    cp_count=32;
    main_ram[BASE>>20]=(RAM+MIB)|0xc02;
    watch_ram=1;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    for (unsigned i=0;i<4;i++)
        for (unsigned j=0;j<7;j++) leaf(modes[i],j);
    printf("PASS: %u paired leaf windows, LR writes, alternate entries, live literals and guards\n",28*N);
    free(main_ram);free(image);free(video);
    return 0;
}
