// SPDX-License-Identifier: GPL-2.0-only
// The word immediately after a native prefix is not part of the prefix
// snapshot. Replace it through a second VA without changing any prefix word.
// Exercise all nine phases including exact exits before/after SWI and MOVS.
#define main firmware_main
#include "icebird.c"
#undef main
enum { CALLER=0x02100080, OTHER=0x02200080, HANDLER=0x03801000, SAMPLES=288 };
static struct sample {
    uint32_t regs[17],pc,op,mode,event,calls,spsr,priv;
} oracle[SAMPLES];

static void run_calls(unsigned mode,unsigned reference)
{
    rpc_batch.reference=reference;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    arm.reg[15]=(CALLER+8) | ((mode&16) ? 0 : 0x2c000000);
    arm.reg[16]=0x200000c0 | mode;
    swi_entries=32;
    rpc_batch.trace=0;
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_TAIL_HANDOFF)
    unsigned calls=rpc_batch.direct_calls, returns=rpc_batch.direct_returns;
#endif
    for (unsigned j=0;j<SAMPLES;j++) {
        const uint32_t live[]={0xef020042,0xe2822001,0x0f020042,0xef020042};
        if (!(j%18)) rpc_write32(OTHER+8,live[(j/18)&3]);
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps!=before+200 || arm.event)
            fatal("Handoff boundary mode=%x sample=%u\n",mode,j);
        struct sample now={.pc=current,.op=last_op,.mode=arm.mode,.event=arm.event,
            .calls=swi_entries-32,.spsr=arm.spsr[SUPERVISOR],.priv=memmode};
        memcpy(now.regs,arm.reg,sizeof now.regs);
        if (reference) oracle[j]=now;
        else if (memcmp(&now,oracle+j,sizeof now))
            fatal("Handoff mismatch mode=%x sample=%u expected=%08x/%08x got=%08x/%08x\n",
                  mode,j,oracle[j].pc,oracle[j].op,current,last_op);
    }
    // The final sample lands exactly on the SWI vector, one pending
    // service ahead of the number already counted by the handler.
    if (arm.reg[2]!=2880 || arm.reg[3]!=4228 || swi_entries-32!=4229 || PC!=8)
        fatal("Both rewritten paths must run\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_TAIL_HANDOFF)
    if (!reference && (rpc_batch.direct_calls-calls<1000 || rpc_batch.direct_returns-returns<1000))
        fatal("Missing direct handoffs SWI=%u return=%u\n",
              rpc_batch.direct_calls-calls,rpc_batch.direct_returns-returns);
#endif
}
int main(int argc,char **argv)
{
    const uint32_t caller[]={
        0xe2800001, // ADD r0,r0,#1
        0xe3100001, // TST r0,#1
        0xef020042, // SWI, ADD or SWIEQ via live alias
        0xe2811001, // ADD r1,r1,#1
        0xeafffffa  // B caller
    };
    image=calloc(1,ROM_WINDOW);
    main_ram=calloc(1,128*MIB);
    video=calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=1;
    arm_reset(CPUModel_SA110);
    cp_count=32;
    main_ram[0]=main_ram[HANDLER>>20]=0xc02;
    main_ram[CALLER>>20]=main_ram[OTHER>>20]=(RAM+MIB)|0xc02;
    image[2]=0xe59ff0f0; // LDR pc,[pc,#0xf0]
    image[0x100/4]=HANDLER;
    image[0x1000/4]=0xe2833001;
    image[0x1000/4+1]=0xe14f5000; // MRS r5,SPSR
    image[0x1000/4+2]=0xe1b0f00e; // MOVS pc,lr
    memcpy(main_ram+(MIB+CALLER%MIB)/4,caller,sizeof caller);
    watch_ram=1;
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    for (unsigned wide=0;wide<=16;wide+=16) {
        run_calls(wide,1);
        run_calls(wide,0);
    }
    puts("PASS: 576 paired handoff windows, live SWI/ADD aliases, predication, USR26/32 and SVC returns");
    if (argc==2 && !strcmp(argv[1],"--bench")) {
        // The last alias rewrite restored an unconditional SWI. A whole
        // number of nine-instruction laps must end at the same guest PC.
        enum { LAPS=400000, COUNT=9*LAPS };
        uint32_t first=PC,mode=arm.mode,a=arm.reg[0],b=arm.reg[1],c=arm.reg[3];
        unsigned native=rpc_batch.translated, calls=swi_entries;
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_TAIL_HANDOFF)
        unsigned direct=rpc_batch.direct_calls,returns=rpc_batch.direct_returns;
#endif
        unsigned long long before=steps,start=rpc_now();
        for (unsigned i=0;i<COUNT/200;i++) arm_exec();
        unsigned long long elapsed=rpc_now()-start;
        if (steps-before!=COUNT || !elapsed || PC!=first || arm.mode!=mode || arm.event ||
            arm.reg[0]!=a+LAPS || arm.reg[1]!=b+LAPS || arm.reg[3]!=c+LAPS || swi_entries-calls!=LAPS)
            fatal("Inconsistent SWI timing run\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_TAIL_HANDOFF)
        if (rpc_batch.direct_calls-direct<LAPS*3/4 || rpc_batch.direct_returns-returns<LAPS*3/4)
            fatal("Too few direct handoffs %u/%u\n",rpc_batch.direct_calls-direct,rpc_batch.direct_returns-returns);
        printf("Direct handlers SWI=%u return=%u\n",rpc_batch.direct_calls-direct,rpc_batch.direct_returns-returns);
#endif
        printf("Synthetic handoff MIPS=%.2f native=%.1f%% steps=%u calls=%u\n",
               2.0*COUNT/elapsed,100.0*(rpc_batch.translated-native)/COUNT,COUNT,swi_entries-calls);
    }
    free(image); free(main_ram); free(video);
    return 0;
}
