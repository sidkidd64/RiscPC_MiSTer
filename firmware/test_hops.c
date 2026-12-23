// SPDX-License-Identifier: GPL-2.0-only
// Cross-block 26-bit transitions in RAM. Writes through a second VA
// touch the same physical page as the code. No ROM or HDD is needed.
#define main firmware_main
#include "icebird.c"
#undef main
enum { START=0x02100000, ALIAS=0x02200000, FRAME=0x02800000, WINDOWS=300 };
struct hop_state {
    ARMState cpu;
    uint32_t *usr[16];
    uint32_t pc,op,priv,word;
};
static struct hop_state oracle[WINDOWS];

static void hop_trial(int scalar,unsigned variant)
{
    rpc_batch.reference=scalar;
    arm_reset(CPUModel_SA110);
    updatemode(SUPERVISOR);
    for (unsigned i=0;i<15;i++) arm.reg[i]=0;
    arm.reg[7]=0xc3;
    arm.reg[8]=FRAME;
    arm.reg[10]=START+64;
    arm.reg[11]=(START+128)|0x0c000002;
    arm.reg[12]=START+192;
    arm.reg[15]=(START+8)|0x0c000003;
    arm.reg[16]=0xc3;
    rpc_write32(FRAME,0x7142b9e3);
    rpc_write32(FRAME+4,START|0x0c000003);
    rpc_write32(ALIAS+72,variant ? 0xe1b0f00b : 0x01b0f00b);
    rpc_write32(ALIAS+204,variant ? 0xe8f98040 : 0x08f98040);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_GUARDED_RETURN)
    unsigned restores=rpc_batch.restore_guards, kept=rpc_batch.watch_kept;
#endif
    for (unsigned i=0;i<WINDOWS;i++) {
        rpc_write32(ALIAS+1020,0x31415926u*i);
        // Patch a live body, then restore it. Both carry paths must
        // read fresh code after a watched or snapshot-backed write.
        if (i==90 || i==150) rpc_write32(ALIAS+64,i==90 ? 0xe0222001 : 0xe0222000);
        unsigned long long before=steps;
        if (arm_exec()!=200 || arm.event || steps-before!=200)
            fatal("Hops boundary variant=%u i=%u\n",variant,i);
        struct hop_state now;
        memset(&now,0,sizeof now);
        memcpy(&now.cpu,&arm,sizeof arm);
        memcpy(now.usr,usrregs,sizeof now.usr);
        now.pc=current; now.op=last_op; now.priv=memmode;
        now.word=rpc_read32(START+1020);
        if (scalar) memcpy(oracle+i,&now,sizeof now);
        else if (memcmp(oracle+i,&now,sizeof now))
            fatal("Hops state variant=%u i=%u pc=%08x/%08x op=%08x/%08x\n",
                  variant,i,now.pc,oracle[i].pc,now.op,oracle[i].op);
    }
    if (arm.reg[0]!=4000 || arm.reg[3]!=4000 || arm.reg[6]!=0x7142b9e3 ||
        arm.reg[9]!=FRAME+8 || arm.mode!=SUPERVISOR || PC!=START)
        fatal("Hops count r0=%u r3=%u pc=%08x mode=%x\n",arm.reg[0],arm.reg[3],PC,arm.mode);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_GUARDED_RETURN)
    if (!scalar && (rpc_batch.restore_guards-restores<3000 || rpc_batch.watch_kept-kept<150))
        fatal("Hops coverage returns=%u kept=%u\n",
              rpc_batch.restore_guards-restores,rpc_batch.watch_kept-kept);
#endif
}
int main(int argc,char **argv)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=1; rpc_batch.trace=0;
    arm_reset(CPUModel_SA110);
    cp_count=32; watch_ram=1;
    main_ram[START>>20]=main_ram[ALIAS>>20]=(RAM+MIB)|0xc02;
    main_ram[FRAME>>20]=(RAM+2*MIB)|0xc02;
    uint32_t code[]={
        0xe2800001,0xe0911000,0xe121f007,0xe1a0f00a, // ADD, ADDS, MSR, MOV pc,r10
        [16]=0xe0222000,0xe1500000,0x01b0f00b,      // EOR, CMP, MOVSEQ pc,r11
        [32]=0xe2833001,0xe1a09008,0xe321f0c2,0xe1a0f00c,
        [48]=0xe5984000,0xe0255004,0xe1500000,0x08f98040 // LDMIAEQ r9!,{r6,pc}^
    };
    memcpy(main_ram+MIB/4,code,sizeof code);
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    for (unsigned v=0;v<2;v++) {
        hop_trial(1,v);
        hop_trial(0,v);
    }
    puts("PASS: 600 paired hop windows, RAM links, aliases and banked returns");
    if (argc==2 && !strcmp(argv[1],"--bench")) {
        enum { COUNT=4500000 };
        unsigned native=rpc_batch.translated;
        unsigned long long before=steps,start=rpc_now();
        for (unsigned i=0;i<COUNT/200;i++) {
            rpc_write32(ALIAS+1020,0x31415926u*i);
            arm_exec();
        }
        unsigned long long elapsed=rpc_now()-start;
        uint32_t digest=0;
        for (unsigned i=0;i<17;i++) digest=digest*31+arm.reg[i];
        if (digest!=0xb30a7e81u || !elapsed || steps-before!=COUNT || arm.event || arm.mode!=SUPERVISOR ||
            PC!=START || arm.reg[0]!=304000 || arm.reg[3]!=304000 || arm.reg[9]!=FRAME+8)
            fatal("Hops timing result mismatch\n");
        printf("Synthetic hops MIPS=%.2f native=%.1f%% steps=%u digest=%08x\n",
               2.0*COUNT/elapsed,100.0*(rpc_batch.translated-native)/COUNT,COUNT,digest);
    }
    free(image); free(main_ram); free(video);
    return 0;
}
