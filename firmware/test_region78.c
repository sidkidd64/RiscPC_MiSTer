// SPDX-License-Identifier: GPL-2.0-only
// Differential test for register-resident loops and their short forms.
// Run exactly the same ROM on the previous JIT, the new one and the
// interpreter. No host instruction addresses or generated code assumed.
#define main firmware_main
#include "icebird.c"
#undef main

enum {
    ROM78=0x03800000, DATA78=0x02800000, ALIAS78=0x02a00000,
};
enum {
    SPLIT78=6, WORD78, BYTE78, COUNT78, RETURN78, SIDE78, TARGET78,
    BACK78, PATHS78, RUNS78=128
};
static unsigned pairs78, retired78, digest78;

static uint32_t branch78(unsigned cond,unsigned from,unsigned to)
{
    return (cond<<28)|0x0a000000|((to-from-2)&0xffffff);
}

static unsigned program78(uint32_t *p,unsigned kind)
{
    unsigned n=0;
    if (kind<SPLIT78) {
        // Exactly two to seven live guest registers. A failed MOV must
        // preserve its old destination. Vary the register shift's low byte.
        p[n++]=0x11a00001; // MOVNE r0,r1
        p[n++]=0xe0a11060; // ADC r1,r1,r0,RRX
        if (kind) p[n++]=0xe0900211; // ADDS r0,r0,r1,LSL r2
        for (unsigned r=3;r<kind+2;r++)
            p[n++]=0xe0200000|(r<<16)|(r<<12)|(r-1); // EOR rN,rN,r(N-1)
        p[n]=branch78(14,n,0);
        return n+1;
    }
    p[0]=0xe0a11060; // ADC r1,r1,r0,RRX
    switch (kind) {
    case SPLIT78:
        p[1]=branch78(14,1,87);
        p[87]=0xe0910213; // ADDS r0,r1,r3,LSL r2
        p[88]=0x21a04001; // MOVCS r4,r1
        p[89]=branch78(14,89,0);
        return 2;
    case WORD78:
    case BYTE78:
        p[1]=kind==WORD78 ? 0xe5972000 : 0xe5572005; // LDR [r7] or LDRB [r7,#-5]
        p[2]=0xe0933002; // ADDS r3,r3,r2
        p[3]=0x21a04001; // MOVCS r4,r1
        p[4]=0xe0855004; // ADD r5,r5,r4
        p[5]=0xe0200005; // EOR r0,r0,r5
        p[6]=branch78(14,6,0);
        return 7;
    case COUNT78:
        p[1]=0xe2500001; // SUBS r0,r0,#1
        p[2]=branch78(1,2,0); // BNE loop
        p[3]=branch78(14,3,0);
        return 3;
    case RETURN78:
        p[1]=0xe2500001;
        p[2]=0x31a0f009; // MOVCC pc,r9 on borrow
        break;
    case SIDE78:
        p[1]=0xe2500001;
        p[2]=branch78(0,2,64); // BEQ second loop
        break;
    case TARGET78:
        p[1]=0xe2500001;
        p[2]=0x11a0f009; // MOVNE pc,r9, possibly back to this loop
        break;
    case BACK78:
        p[1]=0xe1a08009; // MOV r8,r9
        p[2]=0xe0910003; // ADDS r0,r1,r3
        p[3]=0xe1a0f008; // MOV pc,r8, train on loop then change target
        break;
    }
    if (kind!=BACK78) p[3]=branch78(14,3,0);
    // One target inside this grant, a second at the same offset in
    // another grant. Keep the two effects observably different.
    for (unsigned k=64;k<=320;k+=256) {
        p[k]=0xe28cc000|(k==64 ? 1:7); // ADD r12,r12,#1 or #7
        p[k+1]=0xe0a33001;
        p[k+2]=branch78(14,k+2,k);
    }
    return 4;
}

static void trial78(unsigned mode,unsigned kind,unsigned length,unsigned i)
{
    static const unsigned shifts[]={0,1,31,32,33,63,255,256};
    struct result78 { ARMState cpu; unsigned pc,op,priv,psr; } want={0};
    unsigned start=ROM78+4096*kind, entry=i<16 ? 0 : (i/4)%length;
    unsigned irq=(i>>3)&1, low=i&3;
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned r=0;r<15;r++) arm.reg[r]=(i*29+r)*0x31415927u;
        if (kind>=SPLIT78) arm.reg[0]=i%73;
        arm.reg[2]=shifts[(i/4)%8];
        unsigned target=(i&4) ? 320 : 64;
        if ((kind==TARGET78 || kind==BACK78) && (i<32 || (i&16))) target=0;
        arm.reg[9]=(start+4*target)|((i>>2)&3);
        if (kind==BACK78 && entry>1) arm.reg[8]=arm.reg[9];
        arm.reg[15]=(start+4*entry+8)|(mode&16 ? low : (0x0c000000|mode));
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(i>>2)<<28;
        bank_a.mask=bank_a.status=irq ? 0x20 : 0;
        sync_lines();
        if (kind==WORD78 || kind==BYTE78) {
            unsigned bank=(i>>4)&1, off=4*((i*73)&511)+(i&4 ? low : 0);
            unsigned addr=DATA78+off;
            if (!(i&15)) {
                main_ram[DATA78>>20]=(RAM+(2+bank)*MIB)|0xc02;
                cp15_write(0xee080f17,0);
            }
            // Warm the primary grant, write through its physical alias,
            // then revoke some entries. Keep both banks independently marked.
            rpc_read32(addr&~3u);
            rpc_write32(ALIAS78+bank*MIB+(off&~3u),0x51af394bu*(1+i));
            if (i&8) rpc_entry(addr,1)->tag=0;
            arm.reg[7]=addr+(kind==BYTE78 ? 5 : 0);
        }
        unsigned native=rpc_batch.translated, irqs=irq_entries;
        unsigned long long prior=steps;
        if (arm_exec()!=200 || steps-prior!=200 || irq_entries!=irqs ||
            arm.event!=irq || arm.mode!=mode)
            fatal("Region boundary mode=%x path=%u i=%u fast=%u\n",mode,kind,i,fast);
        struct result78 now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode,.psr=cpsr};
        if (!fast) {
            if (native!=rpc_batch.translated) fatal("Region native reference\n");
            want=now;
        } else {
            retired78+=rpc_batch.translated-native;
            if (memcmp(&now.cpu,&want.cpu,sizeof arm) || now.pc!=want.pc ||
                now.op!=want.op || now.priv!=want.priv || now.psr!=want.psr)
                fatal("Region mode=%x path=%u entry=%u i=%u pc=%08x/%08x op=%08x/%08x R15=%08x/%08x\n",
                      mode,kind,entry,i,now.pc,want.pc,now.op,want.op,arm.reg[15],want.cpu.reg[15]);
            for (unsigned r=0;r<17;r++) digest78=digest78*31+arm.reg[r];
        }
    }
    ++pairs78;
}

int main(void)
{
    static const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    unsigned lengths[PATHS78];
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
    main_ram[ROM78>>20]=0xc02;
    for (unsigned b=0;b<2;b++) main_ram[(ALIAS78>>20)+b]=(RAM+(2+b)*MIB)|0xc02;
    for (unsigned k=0;k<PATHS78;k++) lengths[k]=program78(image+1024*k,k);
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    for (unsigned stream=0;stream<2;stream++) {
        rpc_stream_mode(stream);
        for (unsigned m=0;m<4;m++)
            for (unsigned k=0;k<PATHS78;k++)
                for (unsigned i=0;i<RUNS78;i++) trial78(modes[m],k,lengths[k],i);
    }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!retired78) fatal("No native region code\n");
#endif
    unsigned loops=0,loads=0,branches=0;
#if defined(RPC_LOOPS78) && !defined(RPC_CHAIN77)
    if (!rpc_loops78 || !rpc_loads78 || !rpc_branches78) fatal("Missing region, invariant read or branch\n");
    loops=rpc_loops78; loads=rpc_loads78; branches=rpc_branches78;
#endif
    printf("PASS: %u region pairs, native=%u loops=%u loads=%u branches=%u digest=%08x\n",
           pairs78,retired78,loops,loads,branches,digest78);
    free(image); free(main_ram); free(video);
    return 0;
}
