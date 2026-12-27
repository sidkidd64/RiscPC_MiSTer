// SPDX-License-Identifier: GPL-2.0-only
// Local BL and branches across a flag-changing path. End the slice at
// different offsets, including inside the skipped area and the callee.
#define main firmware_main
#include "icebird.c"
#undef main

enum { START84=0x02100400, ALIAS84=0x02200400, DATA84=0x02300000,
       CALL84=14, DOWN84, READ84, FAR84, WIDE84, FIVE84, PATHS84, RUNS84=96 };
static unsigned pairs84,digest84;

static unsigned branch84(unsigned cc,unsigned from,unsigned to)
{
    return (cc<<28)|0x0a000000|((to-from-2)&0xffffff);
}

static void program84(uint32_t *p,unsigned k)
{
    for (int i=-200;i<-1;i++) p[i]=0xe28bb001; // vary the remaining budget
    p[-1]=0xe1a0f00a;
    if (k<CALL84 || k==WIDE84 || k==FIVE84) {
        unsigned b=k==FIVE84 ? 0 : 1, to=b+(k==FIVE84 ? 6 : 4);
        p[0]=0xe1b00000;                  // MOVS r0,r0 (keep C,V)
        p[b]=branch84(k%14,b,to);
        p[b+1]=0xe0b11000;                // ADCS r1,r1,r0
        p[b+2]=0x20b22061;                // ADCSCS r2,r2,r1,RRX
        p[b+3]=k==WIDE84 ? 0xe0934005 : 0xe0933002;
        if (k==FIVE84) {
            p[4]=0x12200001;
            p[5]=0xe0b00003;
        }
        p[to]=0xe0b66061;                // ADCS r6,r6,r1,RRX
        p[to+1]=0xe5978000;              // force cold data guards
        p[to+2]=0x20200006;
        p[to+3]=branch84(14,to+3,0);
    } else if (k==FAR84) {
        p[0]=0xe1500001;                 // compare, no dirty GPR
        p[1]=branch84(2,1,96);
        p[2]=0xe0b11000;
        p[3]=branch84(14,3,0);
        p[96]=0xe0b00001;
        p[97]=branch84(14,97,0);
    } else {
        unsigned b=k==DOWN84 ? 96 : 0, target=b ? 16 : 96;
        if (b) p[0]=branch84(14,0,b);
        p[b]=0xe2900001;                 // ADDS r0,r0,#1
        p[b+1]=0xe0b11002;
        p[b+2]=branch84(14,b+2,target)|0x01000000;
        p[b+3]=0xe0b22003;
        p[b+4]=0xe024400e;               // include complete guest LR
        p[b+5]=branch84(14,b+5,0);
        p[target]=0xe0b33001;
        p[target+1]=k==READ84 ? 0xe5978000 : 0xe033300e;
        p[target+2]=0xe1a0f00e;
    }
}

static void trial84(unsigned mode,unsigned k,unsigned i)
{
    struct state84 { ARMState cpu; unsigned pc,op,priv,psr; } want={0};
    unsigned entry=START84+4096*k, left=i<32 ? 200 : 1+i%32;
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned r=0;r<15;r++) arm.reg[r]=(i*29+r)*0x31415927u;
        if (!(i%5)) arm.reg[0]=0;
        arm.reg[7]=DATA84+(i&3);
        arm.reg[10]=entry;
        arm.reg[15]=(entry-4*(200-left)+8)|(mode&16 ? i&3 : 0x0c000000|mode);
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(i&15)<<28;
        bank_a.mask=bank_a.status=(i&16) ? 0x20 : 0;
        sync_lines();
        if (i&1) rpc_entry(DATA84,1)->tag=0;
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps-before!=200 || arm.mode!=mode || arm.event!=!!(i&16))
            fatal("Carry84 boundary mode=%x path=%u i=%u fast=%u\n",mode,k,i,fast);
        struct state84 now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode,.psr=cpsr};
        if (!fast) want=now;
        else {
            if (memcmp(&now.cpu,&want.cpu,sizeof arm) || now.pc!=want.pc ||
                now.op!=want.op || now.priv!=want.priv || now.psr!=want.psr)
                fatal("Carry84 mode=%x path=%u i=%u pc=%08x/%08x lr=%08x/%08x\n",
                      mode,k,i,now.pc,want.pc,arm.reg[14],want.cpu.reg[14]);
            for (unsigned r=0;r<17;r++) digest84=digest84*31+arm.reg[r];
            digest84=digest84*31+last_op+current;
        }
    }
    ++pairs84;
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
    main_ram[START84>>20]=main_ram[ALIAS84>>20]=(RAM+MIB)|0xc02;
    main_ram[DATA84>>20]=(RAM+2*MIB)|0xc02;
    main_ram[2*MIB/4]=0xc5813497;
    for (unsigned k=0;k<PATHS84;k++) program84(main_ram+MIB/4+256+1024*k,k);
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    for (unsigned stream=0;stream<2;stream++) {
        // The policy switch resets all translations. In the second pass
        // a rejected code watch ends every BL at the call instruction:
        // LR, PC and NZCV must already be correct on this early exit.
        rpc_stream_mode(stream);
        watch_ram=!stream;
        for (unsigned m=0;m<4;m++) for (unsigned k=0;k<PATHS84;k++)
            for (unsigned i=0;i<RUNS84;i++) {
                if (i==RUNS84/2 && (k<CALL84 || k==CALL84 || k==DOWN84)) {
                    // Modify the skipped instruction or callee via a second VA.
                    unsigned index=k<CALL84 ? 3 : k==CALL84 ? 96 : 16;
                    rpc_write32(ALIAS84+4096*k+4*index,0xe2933001+4*stream+m);
                }
                trial84(modes[m],k,i);
            }
    }
#if defined(RPC_V84) && !defined(RPC_NO_CARRY84) && defined(RPC_REQUIRE_NATIVE)
    if (!rpc_batch.call84 || !rpc_batch.join84 || !rpc_batch.flags84)
        fatal("Carry84 missing call %u join %u flags %u\n",
              rpc_batch.call84,rpc_batch.join84,rpc_batch.flags84);
#endif
    printf("PASS: %u carry pairs digest=%08x\n",pairs84,digest84);
    free(image); free(main_ram); free(video);
    return 0;
}
