// SPDX-License-Identifier: GPL-2.0-only
// Full ARM comparison of SWI entry and return across changing privilege.
// Rewrite the vector and its literal through a RAM alias between slices.
#define main firmware_main
#include "icebird.c"
#undef main
enum { VECTOR_ALIAS=0x02100000, CALLER=0x038003f0, FIRST=0x03801000,
       SECOND=0x03801400, WINDOWS=240 };
static struct exception_state {
    ARMState cpu;
    uint32_t *usr[16];
    unsigned pc,op,priv,flags,calls;
} reference[WINDOWS];

static void exception_trial(unsigned mode,int scalar)
{
    rpc_batch.reference=scalar;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    arm.reg[15]=(CALLER+8) | (mode&16 ? 0 : (0x2c000000 | mode));
    arm.reg[16]=0x200000c0 | mode;
    for (unsigned i=8;i<15;i++) arm.reg[i]=0x82600000u+(i<<16);
    arm.super_reg[0]=0x55223300;
    arm.super_reg[1]=0x77114400;
    for (unsigned i=0;i<16;i++) arm.spsr[i]=(i<<28)|0xd0|i;
    swi_entries=32;
    rpc_batch.trace=0;
    for (unsigned j=0;j<WINDOWS;j++) {
        // A live vector can now point back to the caller, even if a
        // different handler completed only one guest instruction ago.
        unsigned offsets[]={0x39c,0x3ec,0x3f0,0x7f0,0xffc};
        unsigned slot=j%6;
        if (slot==5) {
            rpc_write32(VECTOR_ALIAS+8,0xe1b0f00e); // MOVS pc,lr
        } else {
            unsigned off=offsets[slot];
            rpc_write32(VECTOR_ALIAS+8,0xe59ff000|off); // LDR pc,[pc,#off]
            rpc_write32(VECTOR_ALIAS+16+off,(j/6)&1 ? FIRST : SECOND);
        }
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps-before!=200 || arm.event)
            fatal("Exception boundary mode=%x window=%u\n",mode,j);
        struct exception_state now;
        memset(&now,0,sizeof now);
        memcpy(&now.cpu,&arm,sizeof arm);
        memcpy(now.usr,usrregs,sizeof now.usr);
        now.pc=current; now.op=last_op; now.priv=memmode;
        now.flags=cpsr; now.calls=swi_entries;
        if (scalar) memcpy(reference+j,&now,sizeof now);
        else if (memcmp(reference+j,&now,sizeof now))
            fatal("Exception mismatch mode=%x window=%u pc=%08x/%08x op=%08x/%08x\n",
                  mode,j,current,reference[j].pc,last_op,reference[j].op);
    }
    if (!arm.reg[2] || !arm.reg[3] || swi_entries<3000)
        fatal("Both SWI handlers must run\n");
}

int main(void)
{
    static const uint32_t caller[]={
        0xe2800001,0xe3100001, // ADD r0,r0,#1, TST r0,#1
        0x0f020042,0xe2888001, // SWIEQ, ADD r8,r8,#1
        0x1f020042,0xe0299000, // SWINE, EOR r9,r9,r0
        0xef020042,0xe2811001, // SWI, ADD r1,r1,#1
        0xeafffff6              // B caller
    };
    static const uint32_t first[]={
        0xe2822001,0xe28dd004,0xe14f5000,0xe1b0f00e
    }, second[]={
        0xe2833001,0xe24dd008,0xe14f6000,0xe1b0f00e
    };
    image=calloc(1,ROM_WINDOW);
    main_ram=calloc(1,128*MIB);
    video=calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=1;
    arm_reset(CPUModel_SA110);
    main_ram[0]=main_ram[VECTOR_ALIAS>>20]=(RAM+MIB)|0xc02;
    main_ram[CALLER>>20]=0xc02;
    memcpy(image+(CALLER%MIB)/4,caller,sizeof caller);
    memcpy(image+(FIRST%MIB)/4,first,sizeof first);
    memcpy(image+(SECOND%MIB)/4,second,sizeof second);
    watch_ram=1;
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    cp_count=32;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={0,1,2,3,16,17,18,19,23,27,31};
    for (unsigned i=0;i<sizeof modes/sizeof modes[0];++i) {
        exception_trial(modes[i],1);
        exception_trial(modes[i],0);
    }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_TAKEN_SWI)
    // The first SWIEQ follows ADD and TST on the same ROM grant.
    // Every second lap must take it, even at the last two words.
    if (!rpc_batch.conditional_swi) fatal("Missing conditional SWI handoff\n");
    printf("Conditional SWI handoffs=%u\n",rpc_batch.conditional_swi);
#endif
    puts("PASS: 2640 paired SWI windows, 11 banks, vector/literal aliases, predication and live returns");
    // Check both sides of the twelfth-call trace boundary and the
    // normalised X forms. Preparation must never change guest state.
    ARMState snapshot;
    memcpy(&snapshot,&arm,sizeof arm);
    swi_entries=11;
    rpc_batch.trace=0; rpc_batch.boundary=200;
    rpc_swi_prepare(0xef0600c0); // XWimp_Initialise
    if (!rpc_batch.trace || rpc_batch.boundary || !swi_pending || wimp_init!=1)
        fatal("Missing SWI trace or Wimp counter\n");
    rpc_batch.trace=0; rpc_batch.boundary=200;
    rpc_swi_prepare(0xef0600c7);
    rpc_swi_prepare(0xef0400e1);
    rpc_swi_prepare(0xef020005);
    uint32_t saved=arm.reg[0];
    arm.reg[0]=19;
    rpc_swi_prepare(0xef000006);
    arm.reg[0]=saved;
    if (rpc_batch.trace || rpc_batch.boundary!=200 || swi_pending ||
        wimp_poll!=1 || wimp_idle!=1 || desktop.cli!=1 || desktop.wait_sync!=1)
        fatal("SWI monitoring after trace boundary\n");
    paint.resume=4;
    rpc_swi_prepare(0xef020042);
    if (!rpc_batch.trace || rpc_batch.boundary || !swi_pending || swi_entries!=17 ||
        memcmp(&snapshot,&arm,sizeof arm))
        fatal("Lost Paint trace or changed guest state\n");
    puts("PASS: SWI trace boundary, XWimp, CLI, Byte and Paint watches");
    free(image); free(main_ram); free(video);
    return 0;
}
