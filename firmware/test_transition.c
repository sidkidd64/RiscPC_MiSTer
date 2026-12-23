// SPDX-License-Identifier: GPL-2.0-only
// Short 26-bit calls crossing a fetch grant, status reads, SWI and live
// code updates through an alias. No OS, disk or external program is needed.
#define main firmware_main
#include "icebird.c"
#undef main

enum { ENTRY=0x021003e8, ALIAS=0x022003e8, STATUS=0x02100480, EXIT_PC=0x03801000,
       RING_VA=0x02800000, COLLIDE=RING_VA+0x41000, WINDOWS=1024, TRANSITION_STEPS=5000000 };
struct transition_state {
    uint32_t regs[17], pc, op, mode, event, calls, words[16];
};
static struct transition_state expected[WINDOWS];

static struct transition_state transition_sample(void)
{
    struct transition_state s={.pc=current,.op=last_op,.mode=arm.mode,
        .event=arm.event,.calls=swi_entries-32};
    memcpy(s.regs,arm.reg,sizeof s.regs);
    memcpy(s.words,main_ram+2*MIB/4,sizeof s.words);
    return s;
}

static void transition_trial(unsigned scalar)
{
    uint32_t *data=main_ram+2*MIB/4;
    for (unsigned i=0;i<16;++i) data[i]=0x72ec135bu*(i+1);
    rpc_batch.reference=scalar;
    arm_reset(CPUModel_SA110);
    updatemode(USER);
    for (unsigned i=0;i<15;++i) arm.reg[i]=0;
    arm.reg[8]=RING_VA;
    arm.reg[9]=COLLIDE;
    arm.reg[10]=ENTRY;
    arm.reg[11]=STATUS;
    arm.reg[12]=EXIT_PC;
    arm.reg[15]=(ENTRY+8)|0x2c000000;
    swi_entries=32;
    unsigned native=rpc_batch.translated;
    for (unsigned j=0;j<WINDOWS;++j) {
        // Revoke the exact two 1 KiB grants independently. Replace a
        // deferred instruction with a plain ALU word and back again.
        if (!(j%32)) rpc_write32(ALIAS+12,(j&32) ? 0xe0922000 : 0xe0522000);
        if (!(j%64)) rpc_write32(ALIAS+24,(j&64) ? 0xe10f5000 : 0xe2855001);
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps!=before+200 || arm.event)
            fatal("Transition boundary window=%u\n",j);
        struct transition_state s=transition_sample();
        if (scalar) expected[j]=s;
        else if (memcmp(&s,&expected[j],sizeof s)) {
            const struct transition_state *ref=&expected[j];
            for (unsigned i=0;i<17;++i) if (s.regs[i]!=ref->regs[i])
                fprintf(stderr,"r%u expected=%08x got=%08x\n",i,ref->regs[i],s.regs[i]);
            fatal("Transition window=%u PC/op expected=%08x/%08x got=%08x/%08x\n",
                  j,ref->pc,ref->op,s.pc,s.op);
        }
    }
    // Each group of eight 24-instruction laps includes one SWI return.
    if (arm.reg[0]!=8490 || swi_entries-32!=1061) fatal("Wrong transition count\n");
    if (scalar && rpc_batch.translated!=native) fatal("Native reference execution\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!scalar && rpc_batch.translated-native<WINDOWS*20u)
        fatal("Insufficient native transitions\n");
#endif
}

int main(int argc,char **argv)
{
    const uint32_t entry[]={
        0xe2800001, // ADD r0,r0,#1
        0xe200100f, // AND r1,r0,#15
        0xe0884101, // ADD r4,r8,r1,LSL #2
        0xe0922000, // ADDS r2,r2,r0 or SUBS
        0xe0a33002, // ADC r3,r3,r2
        0xe0233000, // EOR r3,r3,r0
        0xe10f5000, // first word in next grant, MRS r5,CPSR or ADD
        0xe0222005, // EOR r2,r2,r5
        0xe1a0f00b  // MOV pc,r11
    },status[]={
        0xe2833007, // ADD r3,r3,#7 (one word before an SPSR read)
        0xe14f6000, // MRS r6,SPSR
        0xe0222006, // EOR r2,r2,r6
        0xe5947000, // LDR r7,[r4]
        0xe0277002, // EOR r7,r7,r2
        0xe5847000, // STR r7,[r4]
        0xe3100007, // TST r0,#7
        0x0f020042, // SWIEQ 0x20042
        0xe1a0f00c  // MOV pc,r12
    },finish[]={
        0xe0833002, // ADD r3,r3,r2
        0xe0a22003, // ADC r2,r2,r3
        0xe310001f, // TST r0,#31
        0x05997000, // LDREQ r7,[r9] replaces the data read grant
        0xe0233007, // EOR r3,r3,r7
        0xe1a0f00a  // MOV pc,r10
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
    main_ram[0]=main_ram[EXIT_PC>>20]=0xc02;
    main_ram[ENTRY>>20]=main_ram[ALIAS>>20]=(RAM+MIB)|0xc02;
    main_ram[RING_VA>>20]=(RAM+2*MIB)|0xc02;
    main_ram[(2*MIB+COLLIDE-RING_VA)/4]=0x1234fedc;
    image[2]=0xe1b0f00e; // MOVS pc,lr
    memcpy(main_ram+(MIB+ENTRY%MIB)/4,entry,sizeof entry);
    memcpy(main_ram+(MIB+STATUS%MIB)/4,status,sizeof status);
    memcpy(image+(EXIT_PC%MIB)/4,finish,sizeof finish);
    watch_ram=1;
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;++i) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    transition_trial(1);
    transition_trial(0);
    printf("PASS: %u paired transition windows\n",WINDOWS);
    if (argc==2 && !strcmp(argv[1],"--bench")) {
        unsigned native=rpc_batch.translated;
        unsigned long long before=steps, start=rpc_now();
        for (unsigned i=0;i<TRANSITION_STEPS/200;++i) arm_exec();
        unsigned long long elapsed=rpc_now()-start;
        struct transition_state s=transition_sample();
        // Scalar continuation of the paired test establishes this digest.
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        if (rpc_batch.translated-native<TRANSITION_STEPS/10) fatal("Native timing path missing\n");
#endif
        uint32_t sum=s.pc^s.op^s.mode^s.calls;
        for (unsigned i=0;i<17;++i) sum=sum*31u+s.regs[i];
        for (unsigned i=0;i<16;++i) sum=sum*31u+s.words[i];
        if (steps-before!=TRANSITION_STEPS || !elapsed || s.event || sum!=0x03358836u ||
            s.pc!=ENTRY || s.calls!=26967 || s.regs[0]!=215744)
            fatal("Transition timing check failed pc=%08x calls=%u count=%u digest=%08x\n",
                  s.pc,s.calls,s.regs[0],sum);
        printf("Synthetic transition MIPS=%.2f native=%.1f%% steps=%u digest=%08x\n",
               2.0*TRANSITION_STEPS/elapsed,100.0*(rpc_batch.translated-native)/TRANSITION_STEPS,TRANSITION_STEPS,sum);
    }
    free(image); free(main_ram); free(video);
    return 0;
}
