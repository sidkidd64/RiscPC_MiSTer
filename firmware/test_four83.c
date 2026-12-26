// SPDX-License-Identifier: GPL-2.0-only
// A direct cross-page entry with 4..7 instructions left. Exercise the
// small-form selector with live NZCV and an exact budget for each exit.
#define main firmware_main
#include "icebird.c"
#undef main

enum { START83=0x02100400, ALIAS83=0x02200400, ROUNDS83=256 };
static unsigned pairs, exact[4], linked[4], digest;

static void trial83(unsigned mode,unsigned round,unsigned left)
{
    struct expected83 { ARMState cpu; unsigned pc,op,priv; } reference={0};
    for (unsigned fast=0;fast<2;fast++) {
        unsigned held=round&1;
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned i=0;i<8;i++) arm.reg[i]=(round+i)*0x31415927u+left;
        arm.reg[10]=START83;
        arm.reg[11]=0;
        arm.reg[15]=(START83-4*(200-left)+8)|(mode&16 ? round&3 : 0x0c000000|mode);
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(round&15)<<28;
        bank_a.mask=bank_a.status=held ? 0x20 : 0;
        sync_lines();
        unsigned parts=rpc_batch.partial,words=rpc_batch.partial_steps;
        unsigned chains=rpc_batch.chains;
        unsigned long long prior=steps;
        if (arm_exec()!=200 || steps-prior!=200 || arm.mode!=mode || arm.event!=held ||
            PC!=START83+4*left || current!=START83+4*(left-1) || arm.reg[11]!=199-left)
            fatal("Four83 boundary mode=%x left=%u round=%u pc=%08x\n",mode,left,round,PC);
        struct expected83 now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode};
        if (!fast) reference=now;
        else {
            if (memcmp(&now.cpu,&reference.cpu,sizeof arm) || now.pc!=reference.pc ||
                now.op!=reference.op || now.priv!=reference.priv)
                fatal("Four83 mismatch mode=%x left=%u round=%u\n",mode,left,round);
            if (rpc_batch.partial-parts==1 && rpc_batch.partial_steps-words==left) {
                if (pccache!=(current>>10)) fatal("Four83 stale fetch tag\n");
                ++exact[left-4];
                linked[left-4]+=rpc_batch.chains!=chains;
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
    main_ram[START83>>20]=main_ram[ALIAS83>>20]=(RAM+MIB)|0xc02;
    uint32_t *p=main_ram+MIB/4+256;
    for (int i=-200;i<-1;i++) p[i]=0xe28bb001;
    p[-1]=0xe1a0f00a;
    const uint32_t code[]={
        0xe2900001,0xe0b11002,0x20833001,0x30244003,
        0xe0a55003,0xe2966001,0xe0a77006,0xe0322067,
        0xe0b11003,0xe0233004,0x12844007,0xe1a0f00a
    };
    memcpy(p,code,sizeof code);
    watch_ram=1;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    for (unsigned k=0;k<4;k++) {
        for (unsigned i=0;i<ROUNDS83;i++) {
            // Patch a word in the extra prefix through an alias.
            if (i==ROUNDS83/2) rpc_write32(ALIAS83+5*4,0xe2966002+k);
            for (unsigned left=4;left<=7;left++) trial83(modes[k],i,left);
        }
    }
    printf("Four83 exact=%u/%u/%u/%u linked=%u/%u/%u/%u\n",
           exact[0],exact[1],exact[2],exact[3],linked[0],linked[1],linked[2],linked[3]);
#if defined(RPC_V83) && !defined(RPC_NO_FOUR83) && defined(RPC_REQUIRE_NATIVE)
    for (unsigned i=0;i<4;i++) if (linked[i]<ROUNDS83)
        fatal("Four83 missing exact linked prefix %u\n",i+4);
#endif
    printf("PASS: %u paired four-to-seven windows, NZCV, IRQ, alias, digest=%08x\n",pairs,digest);
    return 0;
}
