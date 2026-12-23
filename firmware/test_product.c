// SPDX-License-Identifier: GPL-2.0-only
// Mixed-size integer products in the same trace as shifts, predicates,
// carries and memory. Compare every slice with the scalar decoder.
#define main firmware_main
#include "icebird.c"
#undef main

enum { VA=0x02100000, WINDOWS=96, CASES=30 };
static struct product_state {uint32_t regs[17],pc,op;} expected_product[WINDOWS];

static unsigned product_trial(unsigned mode,unsigned variant)
{
    uint32_t base=VA+1024*variant, code[21];
    uint32_t *words=main_ram+MIB/4+256*variant;
    for (unsigned i=0;i<6;i++) {
        unsigned acc=i&1, wide=i>=2, s=(variant+i/2)&1;
        unsigned hi=i+2, lo=(acc||wide) ? (i+1) : 0;
        unsigned cond=variant<15 ? (variant+i)%15 : 14;
        // Rs can coincide with an output. RdLo and RdHi are distinct.
        unsigned rs=(i+variant)%9;
        code[3*i]=0xe599a280; // LDR r10,[r9,#640], clobbers host flags
        code[3*i+1]=(cond<<28)|(wide<<23)|((i>=4)<<22)|(acc<<21)|(s<<20)|
                    (hi<<16)|(lo<<12)|(rs<<8)|0x90; // Rm = r0
        code[3*i+2]=0xe0a88060|hi; // ADC r8,r8,Rhi,RRX consumes carry
    }
    code[18]=0xe2900001; // ADDS r0,r0,#1, signed boundary or zero
    code[19]=0xe0211008; // EOR r1,r1,r8
    code[20]=0xeaffffea; // B word 0
    memcpy(words,code,sizeof code);
    words[640/4]=0x12345678;
    unsigned native=0;
    for (unsigned run=0;run<2;run++) {
        cp15_write(0xee080f17,0);
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned i=0;i<15;i++) arm.reg[i]=(i+variant)*0x92834f21u;
        arm.reg[0]=variant&1 ? 0x7ffffff0 : 0xfffffff0;
        arm.reg[9]=base;
        arm.reg[15]=base+8;
        arm.reg[cpsr]|=(variant<<28) | (mode&16 ? 0xc0 : 0x0c000000) | mode;
        rpc_batch.reference=!run;
        unsigned before=rpc_batch.translated;
        for (unsigned j=0;j<WINDOWS;j++) {
            if (!(j%11)) rpc_entry(base+640,1)->tag=0;
            if (arm_exec()!=200 || arm.event || arm.mode!=mode)
                fatal("Product boundary mode=%x variant=%u window=%u\n",mode,variant,j);
            struct product_state now={.pc=current,.op=last_op};
            memcpy(now.regs,arm.reg,sizeof now.regs);
            if (!run) expected_product[j]=now;
            else if (memcmp(&now,expected_product+j,sizeof now))
                fatal("Product mismatch mode=%x case=%u window=%u pc=%08x\n",mode,variant,j,current);
        }
        native=rpc_batch.translated-before;
        if (!run && native) fatal("Reference ran native code\n");
    }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (native<WINDOWS*140) fatal("Low product coverage %u\n",native);
#endif
    return native;
}

// Independent constants cover both directions of signed overflow,
// carry out of bit 63, negative products and the minimum 32-bit factor.
static void signed_accumulates(void)
{
    static const struct {
        uint32_t a,b;
        uint64_t acc,result;
        unsigned nz;
    } cases[]={
        {1,1,UINT64_MAX,0,4},
        {1,1,INT64_MAX,0x8000000000000000ull,8},
        {0xffffffff,1,0x8000000000000000ull,INT64_MAX,0},
        {0x80000000,0x80000000,0xc000000000000000ull,0,4},
        {0x80000000,0xffffffff,1,0x80000001ull,0},
        {0xffffffff,2,1,UINT64_MAX,8}
    };
    for (unsigned flags=0;flags<=1;flags++) {
        unsigned offset=0x10000+flags*1024;
        uint32_t *p=main_ram+(MIB+offset)/4;
        p[0]=0xe0e32190|(flags<<20); // SMLAL(S) r2,r3,r0,r1
        p[1]=0xe1a04003;             // MOV r4,r3
        p[2]=0xeafffffe;             // stationary branch after one product
        for (unsigned fast=0;fast<2;fast++) {
            rpc_batch.reference=!fast;
            for (unsigned i=0;i<96;i++) {
                unsigned k=i%6;
                arm_reset(CPUModel_SA110);
                updatemode(16|SUPERVISOR);
                arm.reg[0]=cases[k].a;
                arm.reg[1]=cases[k].b;
                arm.reg[2]=(uint32_t)cases[k].acc;
                arm.reg[3]=(uint32_t)(cases[k].acc>>32);
                arm.reg[15]=VA+offset+8;
                arm.reg[16]=0x700000d3;
                unsigned status=flags ? cases[k].nz|3 : 7;
                if (arm_exec()!=200 || arm.event || PC!=VA+offset+8 ||
                    arm.reg[2]!=(uint32_t)cases[k].result ||
                    arm.reg[3]!=(uint32_t)(cases[k].result>>32) ||
                    arm.reg[4]!=arm.reg[3] || arm.reg[16]>>28!=status)
                    fatal("Signed accumulate flags=%u fast=%u i=%u lo=%x hi=%x status=%x\n",
                          flags,fast,i,arm.reg[2],arm.reg[3],arm.reg[16]);
            }
        }
    }
    puts("PASS: 384 signed accumulate slices with known high/low words and flags");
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
    main_ram[VA>>20]=(RAM+MIB)|0xc02;
    watch_ram=1;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    unsigned native=0;
    for (unsigned i=0;i<4;i++)
        for (unsigned j=0;j<CASES;j++) native+=product_trial(modes[i],j);
    signed_accumulates();
    printf("PASS: %u paired windows, MUL/MLA and signed/unsigned long multiplies, native=%u\n",
           4*WINDOWS*CASES,native);
    free(main_ram);free(image);free(video);
    return 0;
}
