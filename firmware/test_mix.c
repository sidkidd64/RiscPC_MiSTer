// SPDX-License-Identifier: GPL-2.0-only
// Synthetic ARMv4 sample accumulation and intermittent read-grant misses.
// Compare all guest registers and both output channels after every slice.
#define main firmware_main
#include "icebird.c"
#undef main

enum { FRAMES=440, SLICES=512, SOURCE=0x1000, SINK=0x2000 };
static struct mix_state {
    uint32_t regs[17], pc, op, output[2*FRAMES];
} expected_mix[SLICES];

// Fractional stepping over signed samples, independent left and right
// gains. Two frames per iteration, then return to the start of the buffer.
// The signed load overwrites its own index register. Its address can be
// odd, including the last byte in a 1 KiB grant.
static const uint32_t stereo[] = {
    0xe0038222, // AND r8,r3,r2,LSR #4
    0xe19a80f8, // LDRSH r8,[r10,r8]
    0xe5956000, // LDR r6,[r5]
    0xe5957004, // LDR r7,[r5,#4]
    0xe0266098, // MLA r6,r8,r0,r6
    0xe0277198, // MLA r7,r8,r1,r7
    0xe0822004, // ADD r2,r2,r4
    0xe4856004, // STR r6,[r5],#4
    0xe4857004, // STR r7,[r5],#4
    0xe0038222, 0xe19a80f8, 0xe5956000, 0xe5957004,
    0xe0266098, 0xe0277198, 0xe0822004, 0xe4856004, 0xe4857004,
    0xe2599002, // SUBS r9,r9,#2
    0x1affffeb, // BNE word 0
    0xe28bb001, // ADD r11,r11,#1
    0xe1a0500c, // MOV r5,r12
    0xe3a09f6e, // MOV r9,#440
    0xeaffffe7  // B word 0
};

static const uint32_t hazards[] = {
    0xe3120004, // TST r2,#4
    0x0a000000, // BEQ word 3, whose load may miss
    0xe0277002, // EOR r7,r7,r2
    0xe11a80f2, // LDRSH r8,[r10,-r2]
    0xe3120001, // TST r2,#1
    0x119a90f2, // LDRSHNE r9,[r10,r2]
    0xe1a06002, // MOV r6,r2
    0xe19660fa, // LDRSH r6,[r6,r10], forwarded base overwritten
    0xe0877006, // ADD r7,r7,r6
    0xe0277008, // EOR r7,r7,r8
    0xe0277009, // EOR r7,r7,r9
    0xe3120002, // TST r2,#2
    0x0a000000, // BEQ word 14, entering the second load
    0xe5956000, // LDR r6,[r5]
    0xe595b004, // LDR r11,[r5,#4]
    0xe0026003, // AND r6,r2,r3
    0xe08c5006, // ADD r5,r12,r6
    0xe5956000, // LDR r6,[r5], rotating, sometimes crossing a grant
    0xe595b004, // LDR r11,[r5,#4]
    0xe4857004, // STR r7,[r5],#4, same alignment and edge cases
    0xe4858004, // STR r8,[r5],#4
    0xe282200f, // ADD r2,r2,#15
    0xe0022003, // AND r2,r2,r3
    0xeaffffe7  // B word 0
};

static unsigned mix_trial(unsigned mode, unsigned variant, unsigned reference)
{
    unsigned stress=variant==1;
    uint32_t base=(mode&16) ? 0x82100000u : 0x02100000u;
    uint32_t *out=main_ram+(MIB+SINK)/4;
    for (unsigned i=0;i<2*FRAMES;i++) out[i]=0x1234567u*(i+3);
    cp15_write(0xee080f17,0);
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    for (unsigned i=0;i<15;++i) arm.reg[i]=0;
    arm.reg[0]=29;
    arm.reg[1]=(uint32_t)-47;
    arm.reg[2]=0x3ff;
    arm.reg[3]=0x7ff;
    arm.reg[4]=37;
    arm.reg[5]=arm.reg[12]=base+SINK;
    arm.reg[9]=FRAMES;
    arm.reg[10]=base+SOURCE;
    arm.reg[15]=base+8+variant*128;
    arm.reg[cpsr]|=0x30000000u | (mode&16 ? 0xc0 : 0x0c000000) | mode;
    rpc_batch.reference=reference;
    unsigned native=rpc_batch.translated, guards=rpc_batch.guards;
    for (unsigned j=0;j<SLICES;++j) {
        // Make the next signed load refill via the slow path.
        if (stress && !(j%4))
            for (unsigned k=0;k<4;k++) rpc_entry(base+SOURCE-2048+1024*k,1)->tag=0;
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps!=before+200 || arm.mode!=mode || arm.event)
            fatal("Mixer boundary mode=%x variant=%u slice=%u\n",mode,variant,j);
        struct mix_state *want=expected_mix+j;
        if (reference) {
            want->pc=current;
            want->op=last_op;
            memcpy(want->regs,arm.reg,sizeof want->regs);
            memcpy(want->output,out,sizeof want->output);
        } else if (current!=want->pc || last_op!=want->op ||
                   memcmp(want->regs,arm.reg,sizeof want->regs) ||
                   memcmp(want->output,out,sizeof want->output))
            fatal("Mixer mismatch mode=%x variant=%u slice=%u pc=%08x expected=%08x\n",
                  mode,variant,j,current,want->pc);
    }
    if (!stress && arm.reg[11]!=SLICES*200/(FRAMES*10+4)) fatal("Mixer did not advance\n");
    native=rpc_batch.translated-native;
    guards=rpc_batch.guards-guards;
    if (reference && native) fatal("Scalar reference translated\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!reference && ((!stress && native<SLICES*190) || (stress && (!native || !guards))))
        fatal("Mixer coverage mode=%x variant=%u native=%u guards=%u\n",mode,variant,native,guards);
#endif
    return native;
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
    watch_ram=1;
    rpc_batch.trace=0;
    cp_count=32;
    main_ram[0x021]=main_ram[0x821]=(RAM+MIB)|0xc02;
    uint32_t *ram=main_ram+MIB/4;
    memcpy(ram,stereo,sizeof stereo);
    memcpy(ram+128/4,hazards,sizeof hazards);
    // Same channel arithmetic, but each pair of output stores now
    // encloses an MLA and a phase update or a flag-setting subtract.
    uint32_t *split=ram+256/4;
    memcpy(split,stereo,sizeof stereo);
    split[5]=stereo[7];   // STR left
    split[6]=stereo[5];   // MLA right
    split[7]=stereo[6];   // ADD phase
    split[14]=stereo[15]; // ADD phase
    split[15]=stereo[16]; // STR left
    split[16]=stereo[14]; // MLA right
    split[17]=stereo[18]; // SUBS count
    split[18]=stereo[17]; // STR right
    for (unsigned i=0;i<1024;i++) ram[(SOURCE-2048)/4+i]=0x80007fffu*(i+1);
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={USER,SUPERVISOR,0x10|USER,0x10|SUPERVISOR};
    unsigned native=0;
    for (unsigned i=0;i<4;i++)
        for (unsigned variant=0;variant<3;variant++) {
            mix_trial(modes[i],variant,1);
            unsigned count=mix_trial(modes[i],variant,0);
            if (variant!=1) native+=count;
        }
    printf("PASS: %u paired slices, signed stereo, unaligned pairs and read misses, stereo native=%u/%u\n",
           12*SLICES,native,8*SLICES*200);
    free(image); free(main_ram); free(video);
    return 0;
}
