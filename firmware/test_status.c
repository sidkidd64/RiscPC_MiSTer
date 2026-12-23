// SPDX-License-Identifier: GPL-2.0-only
// Compare all status transitions with an independent scalar execution.
// A 19-step loop moves the exact end of a slice across every instruction.
#define main firmware_main
#include "icebird.c"
#undef main
enum { STATUS_PC=0x1000, SLICES=190 };
struct status_state {
    ARMState cpu;
    uint32_t *aliases[16];
    unsigned pc,op,priv,flags,word;
};
static struct status_state truth[SLICES];
static void status_trial(unsigned scalar,unsigned mode,unsigned variant)
{
    rpc_batch.reference=scalar;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    arm.reg[15]=(STATUS_PC+variant*1024+8) | (mode&16 ? 0 : (0x0c000000 | mode));
    arm.reg[16]=0x200000c0|mode;
    for (unsigned i=0;i<16;++i) arm.spsr[i]=0x100000c0|mode;
    arm.reg[5]=mode|0x900000c0;
    arm.reg[6]=RAM+0x1000;
    main_ram[1024]=0x1234;
#ifdef RPC_STATUS_HANDOFF
    unsigned before=rpc_batch.direct_psr;
#endif
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_NATIVE_CONTROL)
    unsigned native=rpc_batch.translated;
#endif
    for (unsigned i=0;i<SLICES;++i) {
        if (arm_exec()!=200 || arm.event) fatal("Status boundary\n");
        struct status_state s={.cpu=arm,.pc=current,.op=last_op,.priv=memmode,
                               .flags=cpsr,.word=main_ram[1024]};
        memcpy(s.aliases,usrregs,sizeof s.aliases);
        if (scalar) truth[i]=s;
        else if (memcmp(&s,truth+i,sizeof s))
            fatal("Status result mode=%u variant=%u slice=%u pc=%08x/%08x psr=%08x/%08x\n",
                  mode,variant,i,s.pc,truth[i].pc,s.cpu.reg[16],truth[i].cpu.reg[16]);
    }
    if (arm.reg[0]!=2000 || main_ram[1024]!=0x1234+2000 || arm.mode!=mode)
        fatal("Status loop count r0=%u memory=%u mode=%u\n",arm.reg[0],main_ram[1024],arm.mode);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_STATUS_HANDOFF)
#ifdef RPC_NATIVE_CONTROL
    // Variants 0 and 1 retain the current bank and should stay native.
    // Variant 2 changes the bank twice a lap and must still hand off.
    if (!scalar && variant!=2) {
        if (rpc_batch.direct_psr-before>=1000 || rpc_batch.translated-native<SLICES*180u)
            fatal("Missing inline MSR writes mode=%u variant=%u native=%u direct=%u\n",
                  mode,variant,rpc_batch.translated-native,rpc_batch.direct_psr-before);
    } else
#endif
    if (!scalar && rpc_batch.direct_psr-before<1000) fatal("Missing direct PSR writes\n");
#elif defined(RPC_STATUS_HANDOFF)
    (void)before;
#endif
}
int main(int argc,char **argv)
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
    const unsigned program[]={
        0xe2800001, 0xe5961000, 0xe2811001, 0xe5861000, // load, update, store
        0xe128f005, 0xe10f2000, 0xe0223000, 0xe168f003, // MSR CPSR_f, MRS, EOR, MSR SPSR_f
        0xe3100001, 0x1328f202, 0xe14f4000, 0xe328f201, // TST, conditional MSR, MRS, MSR
        0xe0a77003, 0xe0277004, 0xe121f005, 0xe0222004, // ADC, EOR, MSR control, EOR
        0xe0233007, 0xe368f202, 0xeaffffec              // EOR, MSR SPSR, B start
    };
    for (unsigned kind=0;kind<3;++kind) {
        unsigned *code=image+STATUS_PC/4+kind*256;
        memcpy(code,program,sizeof program);
        if (kind==1) {
            // In USER26 only NZCV changes. In SVC32 the P forms read SPSR.
            code[4]=0xe112f003; code[7]=0xe133f084;
            code[11]=0xe354f201; code[17]=0xe377f001;
        }
        if (kind==2) {
            // SVC32 -> IRQ32 -> SVC32, with a different SPSR in each bank.
            code[4]=0xe321f0d2; code[14]=0xe321f0d3;
        }
        const unsigned modes[]={USER,16|USER,16|SUPERVISOR,16|SYSTEM};
        for (unsigned i=0;i<4;i++) {
            if (kind==2 && i!=2) continue;
            status_trial(1,modes[i],kind);
            status_trial(0,modes[i],kind);
        }
    }
    puts("PASS: 1710 paired PSR windows, 26/32, status masks, comparisons, SVC/IRQ and live stores");
    if (argc==2 && !strcmp(argv[1],"--bench")) {
        // Time 200,000 complete SVC/IRQ laps of the last verified program.
        enum { LAPS=200000, COUNT=19*LAPS };
        unsigned pc=PC, loops=arm.reg[0], data=main_ram[1024], translated=rpc_batch.translated;
        unsigned long long prior=steps, start=rpc_now();
        for (unsigned i=0;i<COUNT/200;++i) arm_exec();
        unsigned long long elapsed=rpc_now()-start;
        if (!elapsed || steps-prior!=COUNT || arm.reg[0]!=loops+LAPS ||
            main_ram[1024]!=data+LAPS || arm.mode!=(16|SUPERVISOR) || PC!=pc || arm.event)
            fatal("Inconsistent status timing run\n");
        printf("Synthetic status MIPS=%.2f native=%.1f%% steps=%u laps=%u\n",
            2.0*COUNT/elapsed,100.0*(rpc_batch.translated-translated)/COUNT,COUNT,LAPS);
    }
    free(image); free(main_ram); free(video);
    return 0;
}
