// SPDX-License-Identifier: GPL-2.0-only
// Differential checks for native back edges and partial final laps.
#define main firmware_main
#include "icebird.c"
#undef main

enum { SLICES=512 };
static struct loop_state {
    uint32_t regs[17], pc, op;
} expected_loop[SLICES];

static const uint32_t loops[][12] = {
    {   // Straight back edge with a new read grant every 15 or 16 laps.
        0xe034400f, // EORS r4,r4,pc (includes 26-bit status)
        0xe0a22003, // ADC r2,r2,r3
        0xe7983009, // LDR r3,[r8,r9]
        0xe2899044, // ADD r9,r9,#68
        0xe009900a, // AND r9,r9,r10
        0xeafffff9  // B word 0
    }, {// Short conditional prefix, including its fall-through path.
        0xe084400f, // ADD r4,r4,pc
        0xe2500001, // SUBS r0,r0,#1
        0x1afffffc, // BNE word 0
        0xe2866001, // ADD r6,r6,#1
        0xe3a0005b, // MOV r0,#91
        0xeafffff9  // B word 0
    }, {// Alternate between an early exit with r0=64 and falling out at 0.
        0xe310003f, // TST r0,#63
        0x0a000006, // BEQ word 9
        0xe024400f, // EOR r4,r4,pc
        0xe7983009, // LDR r3,[r8,r9]
        0xe2899044, // ADD r9,r9,#68
        0xe009900a, // AND r9,r9,r10
        0xe0b22003, // ADCS r2,r2,r3
        0xe2500001, // SUBS r0,r0,#1
        0x1afffff6, // BNE word 0
        0xe2866001, // ADD r6,r6,#1
        0xe2200075, // EOR r0,r0,#117
        0xeafffff3  // B word 0
    }
};

static void loop_trial(unsigned mode, unsigned which, unsigned reference)
{
    uint32_t va=(mode&16) ? 0x83f00000u : 0x03f00000u;
    unsigned off=0xff000+which*128;
    cp15_write(0xee080f17,0);
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    for (unsigned i=0;i<15;++i) arm.reg[i]=0;
    arm.reg[0]=117;
    arm.reg[8]=va;
    arm.reg[10]=0x1fffc;
    arm.reg[15]=va+off+8;
    arm.reg[cpsr]|=0xb0000000u | (mode&16 ? 0xc0 : 0x0c000000) | mode;
    rpc_batch.reference=reference;
    unsigned native=rpc_batch.translated;
    for (unsigned j=0;j<SLICES;++j) {
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps!=before+200 || arm.mode!=mode || arm.event)
            fatal("Loop boundary mode=%x case=%u slice=%u\n",mode,which,j);
        struct loop_state *want=expected_loop+j;
        if (reference) {
            want->pc=current;
            want->op=last_op;
            memcpy(want->regs,arm.reg,sizeof want->regs);
        } else {
            if (current!=want->pc || last_op!=want->op)
                fatal("Loop mode=%x case=%u slice=%u expected=%08x/%08x got=%08x/%08x\n",
                      mode,which,j,want->pc,want->op,current,last_op);
            for (unsigned k=0;k<17;++k)
                if (arm.reg[k]!=want->regs[k])
                    fatal("Loop mode=%x case=%u slice=%u r%u expected=%08x got=%08x\n",
                          mode,which,j,k,want->regs[k],arm.reg[k]);
        }
    }
    if ((which && arm.reg[6]<100) || (which!=1 && !arm.reg[2]))
        fatal("Loop did not advance mode=%x case=%u\n",mode,which);
    if (reference && rpc_batch.translated!=native) fatal("Scalar reference translated\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!reference && rpc_batch.translated==native)
        fatal("No native loop instructions mode=%x case=%u\n",mode,which);
#endif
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
    main_ram[0x03f]=main_ram[0x83f]=(RAM+MIB)|0xc02;
    uint32_t *ram=main_ram+MIB/4;
    for (unsigned i=0;i<0x20000/4;++i) ram[i]=(i+1)*0x91ae3207u;
    for (unsigned i=0;i<3;++i) {
        memcpy(ram+(0xff000+i*128)/4,loops[i],sizeof loops[i]);
        translations[i]=6;
    }
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    const unsigned modes[]={USER,SUPERVISOR,0x10|USER,0x10|SUPERVISOR};
    for (unsigned i=0;i<4;++i)
        for (unsigned j=0;j<3;++j) {
            loop_trial(modes[i],j,1);
            loop_trial(modes[i],j,0);
        }
    printf("PASS: %u paired loop slices, back edges, early exits and late grants, native=%u\n",
           12*SLICES,rpc_batch.translated);
    free(image); free(main_ram); free(video);
    return 0;
}
