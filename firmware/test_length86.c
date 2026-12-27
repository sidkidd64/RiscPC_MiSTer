// SPDX-License-Identifier: GPL-2.0-only
// A direct cross-page entry with 4..11 instructions left. Exercise the
// shared suffix selectors with live NZCV and an exact budget for each exit.
#define main firmware_main
#include "icebird.c"
#undef main

enum { START86=0x02100400, ALIAS86=0x02200400, ROUNDS86=128 };
static unsigned pairs, exact[2][8], linked[2][8], digest;

static void trial86(unsigned mode,unsigned round,unsigned left,unsigned stream)
{
    struct expected86 { ARMState cpu; unsigned pc,op,priv; } reference={0};
    for (unsigned fast=0;fast<2;fast++) {
        unsigned held=round&1;
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned i=0;i<8;i++) arm.reg[i]=(round+i)*0x31415927u+left;
        arm.reg[10]=START86;
        arm.reg[11]=0;
        arm.reg[15]=(START86-4*(200-left)+8)|(mode&16 ? round&3 : 0x0c000000|mode);
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(round&15)<<28;
        bank_a.mask=bank_a.status=held ? 0x20 : 0;
        sync_lines();
        unsigned parts=rpc_batch.partial,words=rpc_batch.partial_steps;
        unsigned chains=rpc_batch.chains;
        unsigned long long prior=steps;
        if (arm_exec()!=200 || steps-prior!=200 || arm.mode!=mode || arm.event!=held ||
            PC!=START86+4*left || current!=START86+4*(left-1) || arm.reg[11]!=199-left)
            fatal("Length86 boundary mode=%x left=%u round=%u pc=%08x\n",mode,left,round,PC);
        struct expected86 now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode};
        if (!fast) reference=now;
        else {
            if (memcmp(&now.cpu,&reference.cpu,sizeof arm) || now.pc!=reference.pc ||
                now.op!=reference.op || now.priv!=reference.priv)
                fatal("Length86 mismatch mode=%x left=%u round=%u\n",mode,left,round);
            if (rpc_batch.partial-parts==1 && rpc_batch.partial_steps-words==left) {
                if (pccache!=(current>>10)) fatal("Length86 stale fetch tag\n");
                ++exact[stream][left-4];
                linked[stream][left-4]+=rpc_batch.chains!=chains;
            }
            for (unsigned r=0;r<17;r++) digest=digest*33+arm.reg[r];
            digest=digest*33+last_op+current;
        }
    }
    ++pairs;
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
    main_ram[START86>>20]=main_ram[ALIAS86>>20]=(RAM+MIB)|0xc02;
    uint32_t *p=main_ram+MIB/4+256;
    for (int i=-200;i<-1;i++) p[i]=0xe28bb001;
    p[-1]=0xe1a0f00a;
    // First pass keeps NZCV dirty across both selectors. The second
    // has only a restored APSR, so the selector reloads it from R15
    // or CPSR. Last pass needs neither save nor restore.
    static const uint32_t codes[][4]={
        {0xe2b00001,0x22800003,0x32b00005,0xe2b00007},
        {0xe2a00001,0x22800003,0x32a00005,0xe2a00007},
        {0xe2800001,0xe2800003,0xe2800005,0xe2800007}
    };
    watch_ram=1;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    for (unsigned stream=0;stream<2;stream++) {
        rpc_stream_mode(stream);
#ifdef RPC_LENGTH86
        rpc_profile79=rpc_profile80=1;
        rpc_count79_begin(2*stream);
#endif
        for (unsigned set=0;set<3;set++) {
            rpc_reset_translations();
            for (unsigned j=0;j<11;j++) p[j]=codes[set][j&3];
            p[11]=0xe1a0f00a;
            for (unsigned k=0;k<4;k++)
                for (unsigned i=0;i<ROUNDS86;i++) {
                    if (i==ROUNDS86/2)
                        rpc_write32(ALIAS86+9*4,codes[set][1]+k+1);
                    for (unsigned left=4;left<=11;left++)
                        trial86(modes[k],i,left,stream);
                }
        }
#ifdef RPC_LENGTH86
        rpc_count79_end(2*stream,1);
#endif
        printf("Length86 stream=%u builds=%u",stream,rpc_batch.blocks);
        for (unsigned i=0;i<8;i++) {
            printf(" n%u=%u/%u",i+4,exact[stream][i],linked[stream][i]);
#if defined(RPC_LENGTH86) && !defined(RPC_NO_FOUR83) && defined(RPC_REQUIRE_NATIVE)
            if (linked[stream][i]<ROUNDS86)
                fatal("Length86 missing exact linked prefix %u in stream %u\n",i+4,stream);
#endif
        }
        putchar('\n');
    }
#if defined(RPC_LENGTH86) && !defined(RPC_NO_FOUR83) && defined(RPC_REQUIRE_NATIVE)
    if (!rpc_batch.compact86 || !rpc_batch.extra86) fatal("Length86 missing shared code\n");
#endif
    printf("PASS: %u prefix pairs, 4-11 words, flags, IRQ and alias digest=%08x\n",pairs,digest);
    free(image); free(main_ram); free(video);
    return 0;
}
