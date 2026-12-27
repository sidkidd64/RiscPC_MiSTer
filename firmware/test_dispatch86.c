// SPDX-License-Identifier: GPL-2.0-only
// Alternate grants on a 20-step orbit. When the last jump consumes
// exactly the slice, it may point into a completely unmapped section.
// It must neither probe that page nor publish it as the previous PC.
#define main firmware_main
#include "icebird.c"
#undef main
enum { A86=0x02100400, B86=A86+1024, OTHER86=0x02200400 };
static unsigned trials86,digest86;

static void orbit86(unsigned mode,unsigned lead,uint32_t last)
{
    struct expected86 { ARMState cpu; unsigned pc,op,priv; } first={0};
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned i=0;i<15;i++) arm.reg[i]=(i+trials86)*0x31415927u;
        arm.reg[0]=0;
        arm.reg[8]=A86;
        arm.reg[9]=B86;
        arm.reg[10]=last;
        arm.reg[15]=(A86+8-4*lead)|(mode&16 ? 0 : 0x0c000000|mode);
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(trials86&15)<<28;
        bank_a.mask=bank_a.status=trials86&32;
        sync_lines();
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps-before!=200 || arm.mode!=mode ||
            arm.event!=!!(trials86&32) ||
            (!lead && (PC!=last || current!=B86+36 || last_op!=0xe1a0f008)))
            fatal("Dispatch86 boundary %u/%x lead=%u PC=%08x site=%08x op=%08x\n",
                  fast,mode,lead,PC,current,last_op);
        struct expected86 got={.cpu=arm,.pc=current,.op=last_op,.priv=memmode};
        if (!fast) first=got;
        else if (memcmp(&got.cpu,&first.cpu,sizeof arm) || first.pc!=got.pc ||
                 first.op!=got.op || first.priv!=got.priv)
            fatal("Dispatch86 mismatch %x lead=%u i=%u\n",mode,lead,trials86);
    }
    for (unsigned i=0;i<17;i++) digest86=digest86*31+arm.reg[i];
    digest86=digest86*31+current+last_op;
    ++trials86;
}
int main(void)
{
    image=calloc(1,ROM_WINDOW);
    main_ram=calloc(1,128*MIB);
    video=calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=watch_ram=1;
    arm_reset(CPUModel_SA110);
    rpc_batch.trace=0;
    cp_count=32;
    main_ram[A86>>20]=main_ram[OTHER86>>20]=(RAM+MIB)|0xc02;
    uint32_t *a=main_ram+MIB/4+256,*b=a+256;
    for (int j=-19;j<0;++j) a[j]=0xe28cc001;
    a[0]=0xe2800001;                    // ADD r0,r0,#1
    for (unsigned j=1;j<9;++j) a[j]=0xe0b11002;
    a[9]=0xe1a0f009;                    // MOV pc,r9
    for (unsigned j=0;j<7;++j) b[j]=0xe2933001;
    b[7]=0xe350000a;                    // CMP r0,#10
    b[8]=0x01a0800a;                    // MOVEQ r8,r10
    b[9]=0xe1a0f008;                    // MOV pc,r8
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
#ifdef RPC_DISPATCH86
    rpc_profile79=rpc_profile80=1;
    rpc_count79_begin(0);
#endif
    for (unsigned k=0;k<4;k++)
        for (unsigned j=0;j<256;j++) {
            if (!(j%64)) rpc_reset_translations();
            if (!(j%47)) rpc_write32(OTHER86+1024+4,0xe2933001+j/47);
            orbit86(modes[k],0,A86);
            for (unsigned lead=0;lead<20;lead++)
                orbit86(modes[k],lead,0x02c00000+4*j);
        }
#ifdef RPC_DISPATCH86
    rpc_count79_end(0,1);
#ifdef RPC_REQUIRE_NATIVE
    if (!rpc_batch.sample86 || rpc_batch.first86>rpc_batch.sample86 || !rpc_batch.chains)
        fatal("Dispatch86 missing native activity\n");
#endif
#endif
    printf("PASS: %u cross-page pairs, exact unmapped targets and IRQs digest=%08x\n",
           trials86,digest86);
    free(image); free(main_ram); free(video);
    return 0;
}
