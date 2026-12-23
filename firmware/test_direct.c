// SPDX-License-Identifier: GPL-2.0-only
// Indirect self-links. A loop reaches all thirteen slice endings, then
// starts overwriting its own future instructions through another VA.
#define main firmware_main
#include "icebird.c"
#undef main
enum { CODE=0x02100000, ALIAS=0x02200000, LENGTH=13, WINDOWS=130 };
static struct direct_state {
    ARMState cpu;
    unsigned pc,op,priv,code[LENGTH],data[2];
} expected[WINDOWS];

static void direct_trial(unsigned mode,unsigned kind,unsigned offset)
{
    static const unsigned stores[]={
        0xe5885000, // STR r5,[r8]
        0xe8880060, // STMIA r8,{r5,r6}
        0xe8c80060  // STMIA r8,{r5,r6}^
    };
    unsigned body[LENGTH]={
        0xe2800001,0xe0222000,0,0xe0922000,
        0xe2811001,0xe2833001,0xe0a44000,0xe0277002,
        0xe2844003,0xe0233007,0xe0a22004,0xe2877007,
        0xe1a0f00a // MOV pc,r10
    };
    body[2]=stores[kind];
    const unsigned start=CODE+offset,other=ALIAS+offset,data=ALIAS+0x10000;
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        arm.reg[10]=start;
        arm.reg[15]=(start+8)|(mode&16 ? 0 : (0x0c000000|mode));
        arm.reg[16]=0xc0|mode;
        for (unsigned i=0;i<LENGTH;i++) rpc_write32(other+4*i,body[i]);
        rpc_write32(data,0); rpc_write32(data+4,0);
        unsigned chains=rpc_batch.chains;
        for (unsigned j=0;j<WINDOWS;j++) {
            // Alternate ordinary data and code stores from the exact
            // same block. Mutate the last arithmetic op externally too.
            arm.reg[8]=j%13==12 ? other+16 : data;
            arm.reg[5]=0xe2811000|(2+j);
            arm.reg[6]=0xe2833000|(3+j);
            if (j%19==15) rpc_write32(other+44,0xe2877000|(1+j));
            unsigned long long before=steps;
            unsigned n=200*(j+1);
            if (arm_exec()!=200 || steps-before!=200 || arm.event || arm.mode!=mode ||
                PC!=start+4*(n%LENGTH) || current!=start+4*((n-1)%LENGTH))
                fatal("Self-link boundary mode=%u kind=%u window=%u pc=%08x\n",mode,kind,j,PC);
            struct direct_state now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode};
            memcpy(now.code,main_ram+(MIB+offset)/4,sizeof now.code);
            memcpy(now.data,main_ram+(MIB+0x10000)/4,sizeof now.data);
            if (!fast) expected[j]=now;
            else if (memcmp(&now,expected+j,sizeof now))
                fatal("Stale self-link mode=%u kind=%u window=%u pc=%08x\n",mode,kind,j,PC);
        }
        if (!fast && chains!=rpc_batch.chains) fatal("Native link in scalar reference\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        if (fast && chains==rpc_batch.chains) fatal("Missing indirect self-links\n");
#endif
    }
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
    cp_count=32;
    main_ram[CODE>>20]=main_ram[ALIAS>>20]=(RAM+MIB)|0xc02;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    unsigned runs=0;
    for (unsigned watch=0;watch<2;watch++) {
        watch_ram=watch;
        for (unsigned i=0;i<4;i++)
            for (unsigned kind=0;kind<3;kind++)
                direct_trial(modes[i],kind,1024*(++runs)-4*LENGTH);
    }
    printf("PASS: %u direct loop pairs, STR/STM/STM^ aliases, grant ends, watches, chains=%u\n",
           runs*WINDOWS,rpc_batch.chains);
    free(image);free(main_ram);free(video);
    return 0;
}
