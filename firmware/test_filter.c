// SPDX-License-Identifier: GPL-2.0-only
// Original packed-pixel filter, byte stream and indexing hazards. Check the
// A32 backend against the scalar interpreter after every scheduling slice.
#define main firmware_main
#include "icebird.c"
#undef main

enum { IN=0x4000+381, OUT=0x8000, SLICES=256 };
static struct filter_state {
    uint32_t regs[17],pc,op,out[512];
} expected[SLICES];

static const uint32_t stripes[]={
    0xe5904280, // ldr r4,[r0,#640]
    0xe5905284, // ldr r5,[r0,#644]
    0xe5906288, // ldr r6,[r0,#648]
    0xe004700a, // and r7,r4,r10
    0xe006800a, // and r8,r6,r10
    0xe0877008, // add r7,r7,r8
    0xe005800a, // and r8,r5,r10
    0xe0877088, // add r7,r7,r8,lsl #1
    0xe5104278, // ldr r4,[r0,#-632]
    0xe5105280, // ldr r5,[r0,#-640]
    0xe510627c, // ldr r6,[r0,#-636]
    0xe004800a, // and r8,r4,r10
    0xe0877008, // add r7,r7,r8
    0xe005800a, // and r8,r5,r10
    0xe0877008, // add r7,r7,r8
    0xe006800a, // and r8,r6,r10
    0xe0877088, // add r7,r7,r8,lsl #1
    0xe00a71a7, // and r7,r10,r7,lsr #3
    0xe02783e9, // eor r8,r7,r9,ror #7
    0xe0879009, // add r9,r7,r9
    0xe5817010, // str r7,[r1,#16]
    0xe5818008, // str r8,[r1,#8]
    0xe581900c, // str r9,[r1,#12]
    0xe2800005, // add r0,r0,#5
    0xe281100c, // add r1,r1,#12
    0xe2522001, // subs r2,r2,#1
    0x1affffe4, // bne stripes
    0xe1a0000b, // mov r0,r11
    0xe1a0100c, // mov r1,r12
    0xe1a02003, // mov r2,r3
    0xeaffffe0, // b stripes
};
static const uint32_t bytes[]={
    0xe4d04001, // ldrb r4,[r0],#1
    0xe4d05001, // ldrb r5,[r0],#1
    0xe4d06001, // ldrb r6,[r0],#1
    0xe0847085, // add r7,r4,r5,lsl #1
    0xe0878006, // add r8,r7,r6
    0xe0289009, // eor r9,r8,r9
    0xe4c17001, // strb r7,[r1],#1
    0xe4c18001, // strb r8,[r1],#1
    0xe4c19001, // strb r9,[r1],#1
    0xe5508002, // ldrb r8,[r0,#-2]
    0xe5d09009, // ldrb r9,[r0,#9]
    0xe5d05003, // ldrb r5,[r0,#3]
    0xe5c19003, // strb r9,[r1,#3]
    0xe5c15001, // strb r5,[r1,#1]
    0xe5c18000, // strb r8,[r1]
    0xe2522001, // subs r2,r2,#1
    0x1affffee, // bne bytes
    0xe1a0000b, // mov r0,r11
    0xe1a0100c, // mov r1,r12
    0xe1a02003, // mov r2,r3
    0xeaffffea, // b bytes
};
static const uint32_t hazards[]={
    0xe3120001, // tst r2,#1
    0x0a000001, // beq middle
    0xe5904280, // ldr r4,[r0,#640]
    0xe5905284, // ldr r5,[r0,#644]
    0xe5906288, // ldr r6,[r0,#648]
    0xe0a99004, // adc r9,r9,r4
    0xe5905501, // ldr r5,[r0,#1281]
    0xe5906505, // ldr r6,[r0,#1285]
    0xe5906509, // ldr r6,[r0,#1289]
    0xe0868005, // add r8,r6,r5
    0xe5818010, // str r8,[r1,#16]
    0xe5819010, // str r9,[r1,#16]
    0xe5815008, // str r5,[r1,#8]
    0xe5904003, // ldr r4,[r0,#3]
    0xe5907008, // ldr r7,[r0,#8]
    0xe0299004, // eor r9,r9,r4
    0xe0299007, // eor r9,r9,r7
    0xe4904004, // ldr r4,[r0],#4
    0xe4905004, // ldr r5,[r0],#4
    0xe4906004, // ldr r6,[r0],#4
    0xe4814004, // str r4,[r1],#4
    0xe4815004, // str r5,[r1],#4
    0xe4816004, // str r6,[r1],#4
    0xe1a08000, // mov r8,r0
    0xe5184010, // ldr r4,[r8,#-16]
    0xe5188004, // ldr r8,[r8,#-4]
    0xe0288004, // eor r8,r8,r4
    0xe0a99008, // adc r9,r9,r8
    0xe2522001, // subs r2,r2,#1
    0x1affffe1, // bne hazards
    0xe1a0000b, // mov r0,r11
    0xe1a0100c, // mov r1,r12
    0xe1a02003, // mov r2,r3
    0xeaffffdd, // b hazards
};

static void filter_trial(unsigned mode,unsigned kind,unsigned ref)
{
    uint32_t va=(mode&16) ? 0x82100000u : 0x02100000u;
    uint32_t *out=main_ram+(MIB+OUT)/4;
    for (unsigned i=0;i<512;i++) out[i]=0x637b13u*(i+3);
    cp15_write(0xee080f17,0);
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    for (unsigned i=0;i<15;i++) arm.reg[i]=0;
    arm.reg[0]=arm.reg[11]=va+IN;
    arm.reg[1]=arm.reg[12]=va+OUT+1015;
    arm.reg[2]=arm.reg[3]=kind==1 ? 251 : 79;
    arm.reg[10]=0x03e003e0; // green channel of two RGB555 pixels
    arm.reg[15]=va+8+256*kind;
    arm.reg[cpsr]|=(mode&16 ? 0xb00000c0 : 0xbc000000)|mode;
    rpc_batch.reference=ref;
    unsigned before=rpc_batch.translated;
    for (unsigned i=0;i<SLICES;i++) {
        // Force one page to refill regularly. The output starts just
        // before a grant boundary and spans two separately checked grants.
        if (i%7==0) rpc_entry(va+IN,1)->tag=0;
        if (i%11==0) rpc_entry(va+OUT+1024,2)->tag=0;
        unsigned long long old=steps;
        if (arm_exec()!=200 || arm.mode!=mode || arm.event || steps!=old+200)
            fatal("Filter boundary mode=%x case=%u slice=%u\n",mode,kind,i);
        struct filter_state *want=expected+i;
        if (ref) {
            want->pc=current;
            want->op=last_op;
            memcpy(want->regs,arm.reg,sizeof want->regs);
            memcpy(want->out,out,sizeof want->out);
        } else if (want->pc!=current || want->op!=last_op ||
                   memcmp(want->regs,arm.reg,sizeof want->regs) ||
                   memcmp(want->out,out,sizeof want->out))
            fatal("Filter mismatch mode=%x case=%u slice=%u PC=%08x expected=%08x\n",
                  mode,kind,i,current,want->pc);
    }
    if (!arm.reg[9] || (ref && rpc_batch.translated!=before))
        fatal("Unexpected filter state mode=%x case=%u\n",mode,kind);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!ref && rpc_batch.translated-before<SLICES*150)
        fatal("Filter native coverage mode=%x case=%u translated=%u\n",
              mode,kind,rpc_batch.translated-before);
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
    main_ram[0x021]=main_ram[0x821]=(RAM+MIB)|0xc02;
    uint32_t *ram=main_ram+MIB/4;
    for (unsigned i=0;i<OUT/4;i++) ram[i]=(i+1)*0x922ce773u;
    memcpy(ram,stripes,sizeof stripes);
    memcpy(ram+64,bytes,sizeof bytes);
    memcpy(ram+128,hazards,sizeof hazards);
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={USER,SUPERVISOR,0x10|USER,0x10|SUPERVISOR};
    for (unsigned i=0;i<4;i++) for (unsigned k=0;k<3;k++) {
        filter_trial(modes[i],k,1);
        filter_trial(modes[i],k,0);
    }
    printf("PASS: %u paired filter slices, RGB555, byte streams, overlaps, joins and grant edges, native=%u\n",
           12*SLICES,rpc_batch.translated);
    free(image); free(main_ram); free(video);
    return 0;
}
