// SPDX-License-Identifier: GPL-2.0-only
// Ten instructions per lap. All four entry PCs collide in the 85
// predictor. The indirect jump also ends an exact 200-word slice.
#define main firmware_main
#include "icebird.c"
#undef main
enum { START85=0x02100000, ALIAS85=0x02200000, GAP85=0x1004 };
static uint32_t digest85;
static unsigned pairs85;

static void orbit85(unsigned mode,unsigned from,unsigned to)
{
    struct expected85 { ARMState cpu; unsigned pc,op,priv; } want={0};
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned i=0;i<15;i++) arm.reg[i]=(i+pairs85)*0x31415927u;
        arm.reg[10]=START85+GAP85*to;
        arm.reg[15]=(START85+GAP85*from+8)|(mode&16 ? 0 : 0x0c000000|mode);
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(pairs85&15)<<28;
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps-before!=200 || arm.mode!=mode || arm.event ||
            PC!=arm.reg[10] || current!=arm.reg[10]+36 || last_op!=0xe1a0f00a)
            fatal("Dispatch85 boundary mode=%x from=%u to=%u fast=%u PC=%08x site=%08x op=%08x\n",
                  mode,from,to,fast,PC,current,last_op);
        struct expected85 got={.cpu=arm,.pc=current,.op=last_op,.priv=memmode};
        if (!fast) want=got;
        else if (memcmp(&want.cpu,&got.cpu,sizeof arm) || want.pc!=got.pc ||
                 want.op!=got.op || want.priv!=got.priv)
            fatal("Dispatch85 state mode=%x from=%u to=%u i=%u\n",mode,from,to,pairs85);
    }
    for (unsigned r=0;r<17;r++) digest85=digest85*31+arm.reg[r];
    digest85=digest85*31+current+last_op;
    ++pairs85;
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
    main_ram[START85>>20]=main_ram[ALIAS85>>20]=(RAM+MIB)|0xc02;
    for (unsigned k=0;k<4;k++) {
        uint32_t *p=main_ram+(MIB+GAP85*k)/4;
        for (unsigned j=0;j<9;j++)
            p[j]=(j&1 ? 0xe0b11000 : 0xe2900001+k);
        p[9]=0xe1a0f00a;
    }
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
#ifdef RPC_DISPATCH85
    rpc_profile79=rpc_profile80=1;
    rpc_count79_begin(0);
#endif
    for (unsigned m=0;m<4;m++)
        for (unsigned i=0;i<4096;i++) {
            if (!(i%1024)) rpc_reset_translations();
            if (!(i%257)) rpc_write32(ALIAS85+GAP85*(i%4)+8,0xe2900001+(i>>6));
            orbit85(modes[m],(i>>5)&3,(i>>2)&3);
        }
#ifdef RPC_DISPATCH85
    rpc_count79_end(0,1);
#ifdef RPC_REQUIRE_NATIVE
    if (!rpc_batch.hits85 || rpc_batch.hits85>=rpc_batch.probes85 || !rpc_batch.exact85)
        fatal("Dispatch85 missing hit, conflict or exact exit\n");
#endif
#endif
    printf("PASS: %u predictor pairs, exact exits and alias patches digest=%08x\n",
           pairs85,digest85);
    free(image); free(main_ram); free(video);
    return 0;
}
