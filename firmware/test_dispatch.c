// SPDX-License-Identifier: GPL-2.0-only
// Synthetic 26-bit event dispatch with a tiny SWI vector, no private ROM.
// Compare every 200-instruction boundary, including the ring and stack.
#define main firmware_main
#include "icebird.c"
#undef main

enum { CALLER=0x02100000, DISPATCH=0x03801000, TABLE=0x03801100,
       FINISH=0x03804000, RING=0x02800000, WINDOWS=1024, TIMED_WINDOWS=50000 };
static struct dispatch_state {
    uint32_t regs[17], pc, op, mode, calls, words[258];
} baseline[WINDOWS];

static void dispatch_trial(unsigned scalar)
{
    uint32_t *data=main_ram+2*MIB/4;
    for (unsigned i=0;i<258;++i) data[i]=i*0x725ae1du;
    rpc_batch.reference=scalar;
    arm_reset(CPUModel_SA110);
    updatemode(USER);
    for (unsigned i=0;i<15;++i) arm.reg[i]=0;
    arm.reg[1]=0x13271327;
    arm.reg[8]=RING;
    arm.reg[9]=TABLE;
    arm.reg[10]=DISPATCH;
    arm.reg[11]=FINISH;
    arm.reg[13]=RING+258*4;
    arm.reg[15]=(CALLER+8)|0x2c000000;
    swi_entries=32; // skip first-call tracing
    unsigned before_links=rpc_batch.chains;
    for (unsigned j=0;j<WINDOWS;++j) {
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps!=before+200 || arm.event)
            fatal("Dispatch boundary window=%u\n",j);
        struct dispatch_state now={.pc=current,.op=last_op,.mode=arm.mode,.calls=swi_entries};
        memcpy(now.regs,arm.reg,sizeof now.regs);
        memcpy(now.words,data,sizeof now.words);
        if (scalar) baseline[j]=now;
        else if (memcmp(&now,baseline+j,sizeof now))
            fatal("Dispatch mismatch window=%u PC/op expected=%08x/%08x got=%08x/%08x\n",
                  j,baseline[j].pc,baseline[j].op,current,last_op);
    }
    // Each lap costs 22 instructions plus MOVS pc,lr every 32nd lap.
    if (arm.reg[0]!=9296 || swi_entries-32!=290) fatal("Wrong dispatch count\n");
    if (scalar && rpc_batch.chains!=before_links) fatal("Scalar followed native chain\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!scalar && rpc_batch.chains==before_links) fatal("No native dispatch links\n");
#endif
}

int main(int argc, char **argv)
{
    const uint32_t caller[]={
        0xe2800001, // ADD r0,r0,#1
        0xe20070ff, // AND r7,r0,#255
        0xe0886107, // ADD r6,r8,r7,LSL #2
        0xe5962000, // LDR r2,[r6]
        0xe2007003, // AND r7,r0,#3
        0xe1a0e00f, // MOV lr,pc
        0xe1a0f00a, // MOV pc,r10
        0xe5862000, // STR r2,[r6]
        0xe310001f, // TST r0,#31
        0x0f020042, // SWIEQ 0x20042
        0xeafffff4  // B caller
    }, dispatch[]={
        0xe92d4010, // STMDB sp!,{r4,lr}
        0xe5983004, // LDR r3,[r8,#4]
        0xe0924003, // ADDS r4,r2,r3
        0xe799f107  // LDR pc,[r9,r7,LSL #2]
    }, finish[]={
        0xe3120008, // TST r2,#8
        0x10811002, // ADDNE r1,r1,r2
        0xe8bd8010  // LDMIA sp!,{r4,pc}
    };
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
    main_ram[0]=main_ram[DISPATCH>>20]=0xc02;
    main_ram[CALLER>>20]=(RAM+MIB)|0xc02;
    main_ram[RING>>20]=(RAM+2*MIB)|0xc02;
    image[2]=0xe1b0f00e; // MOVS pc,lr
    memcpy(main_ram+MIB/4,caller,sizeof caller);
    memcpy(image+(DISPATCH%MIB)/4,dispatch,sizeof dispatch);
    memcpy(image+(FINISH%MIB)/4,finish,sizeof finish);
    for (unsigned i=0;i<4;i++) {
        unsigned off=0x2000+0x400*i;
        image[(TABLE%MIB)/4+i]=0x03800000+off;
        image[off/4]=0xe0242061;     // EOR r2,r4,r1,RRX
        image[off/4+1]=0xe0a11003;   // ADC r1,r1,r3
        image[off/4+2]=0xe2822001+i; // ADD r2,r2,#(i+1)
        image[off/4+3]=0xe1a0f00b;   // MOV pc,r11
    }
    watch_ram=1;
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;++i) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    dispatch_trial(1);
    dispatch_trial(0);
    printf("PASS: %u paired dispatch windows, calls=%u rings=%u links=%u\n",
           WINDOWS,swi_entries-32,arm.reg[0],rpc_batch.chains);
    if (argc==2 && !strcmp(argv[1],"--bench")) {
        unsigned links=rpc_batch.chains, native=rpc_batch.translated;
        unsigned long long before=steps, start=rpc_now();
        for (unsigned i=0;i<TIMED_WINDOWS;++i) arm_exec();
        unsigned long long elapsed=rpc_now()-start;
        // Reference digest after continuing the scalar loop for 10M steps.
        uint32_t sum=0;
        for (unsigned i=0;i<258;++i) sum=sum*31u+main_ram[2*MIB/4+i];
        if (steps-before!=TIMED_WINDOWS*200u || !elapsed || sum!=0xc81bb03fu ||
            current!=0x03802408 || arm.reg[1]!=0xc9f69f6bu || swi_entries-32!=14474)
            fatal("Dispatch timing check failed pc=%08x r1=%08x RAM=%08x\n",
                  current,arm.reg[1],sum);
        printf("Synthetic dispatch MIPS=%.2f native=%.1f%% links=%u pc=%08x r1=%08x\n",
               2.0*(steps-before)/elapsed,100.0*(rpc_batch.translated-native)/(steps-before),
               rpc_batch.chains-links,current,arm.reg[1]);
    }
    free(image); free(main_ram); free(video);
    return 0;
}
