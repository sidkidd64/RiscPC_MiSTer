// SPDX-License-Identifier: GPL-2.0-only
// One hot 26-bit program, shared by USER and SVC at identical addresses.
// Two laps take 29 steps so every exit eventually ends a 200-step window.
#define main firmware_main
#include "icebird.c"
#undef main

enum { START=0x03800000, LOAD_PC=START+1024, LAND=START+2048,
       FRAME=0x028003f8, MIRROR=0x029003f8, WINDOWS=128 };
static struct sample {
    uint32_t regs[17], pc, op, mode, privilege;
} expected[WINDOWS];

static void trial(unsigned scalar,unsigned mode,unsigned change)
{
    rpc_batch.reference=scalar;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    arm.reg[8]=FRAME;
    arm.reg[10]=LOAD_PC|0xa4000003; // N,C,F,SVC
    arm.reg[11]=LOAD_PC|0x48000000|(change==1 ? USER : SUPERVISOR);
    arm.reg[12]=FRAME+1020;
    arm.reg[15]=(START+8)|0x0c000000|mode;
    unsigned native=rpc_batch.translated;
    for (unsigned j=0;j<WINDOWS;++j) {
        // Both stacks end at a grant boundary. Change the data and the
        // saved flags through a second VA without changing the instructions.
        if (!(j%8)) {
            uint32_t flags=(j&8) ? 0x80000000u : 0x10000000u;
            rpc_write32(MIRROR,0x76543210u+j);
            rpc_write32(MIRROR+4,LAND|flags|0x08000003);
            rpc_write32(MIRROR+1020,0x11223344u-j);
            rpc_write32(MIRROR+1024,0xaabbccddu+j);
            rpc_write32(MIRROR+1028,LAND|(flags^0x90000000u)|0x04000000|(change==2 ? USER : SUPERVISOR));
        }
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps!=before+200 || arm.event ||
            arm.mode!=(change ? USER : mode) ||
            (!mode && (arm.reg[15]&0x0c000003)!=0x0c000000))
            fatal("Return boundary mode=%u change=%u window=%u\n",mode,change,j);
        struct sample now={.pc=current,.op=last_op,.mode=arm.mode,.privilege=memmode};
        memcpy(now.regs,arm.reg,sizeof now.regs);
        if (scalar) expected[j]=now;
        else if (memcmp(&now,expected+j,sizeof now))
            fatal("Return mismatch mode=%u change=%u window=%u PC/op=%08x/%08x R15 expected=%08x got=%08x\n",
                  mode,change,j,current,last_op,expected[j].regs[15],arm.reg[15]);
    }
    if (arm.reg[0]!=1766 || arm.reg[1]!=883 || arm.reg[2]!=883 || arm.reg[7]<800 ||
        arm.reg[13]<800 || !arm.reg[4] || !arm.reg[5] || !arm.reg[6])
        fatal("Both return paths must run\n");
    if (scalar && rpc_batch.translated!=native) fatal("Native reference execution\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!scalar && rpc_batch.translated-native<WINDOWS*20u) fatal("No hot return code\n");
#endif
}

int main(void)
{
    const uint32_t branch[]={
        0xe2800001, 0xe1a09008, // ADD r0,r0,#1, MOV r9,r8
        0xe3100001, 0x01b0f00a, // TST r0,#1, MOVSEQ pc,r10
        0xe2811001, 0xe0233000, // ADD r1,r1,#1, EOR r3,r3,r0
        0xe1b0f00b              // MOVS pc,r11
    },load[]={
        0x02822001, 0xe0a33000, // ADDEQ r2,r2,#1, ADC r3,r3,r0
        0xe3100001, 0x08f98010, // TST r0,#1, LDMEQIA r9!,{r4,pc}^
        0xe1a0900c, 0xe8f98060  // MOV r9,r12, LDMIA r9!,{r5,r6,pc}^
    },land[]={
        0x42877001, 0x628dd001, // ADDMI r7,r7,#1, ADDVS r13,r13,#1
        0xe08ee009, 0xeafffdfb  // ADD r14,r14,r9, B START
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
    main_ram[START>>20]=0xc02;
    main_ram[FRAME>>20]=main_ram[MIRROR>>20]=(RAM+2*MIB)|0xc02;
    memcpy(image,branch,sizeof branch);
    memcpy(image+256,load,sizeof load);
    memcpy(image+512,land,sizeof land);
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;++i) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    for (unsigned i=0;i<4;++i) {
        unsigned mode=i ? SUPERVISOR : USER, change=i ? i-1 : 0;
        trial(1,mode,change);
        trial(0,mode,change);
    }
    puts("PASS: 512 paired windows, USER26 and SVC26 MOVS and LDM^ returns, live aliases and mode switches");
    free(image); free(main_ram); free(video);
    return 0;
}
