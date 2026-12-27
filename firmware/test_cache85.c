// SPDX-License-Identifier: GPL-2.0-only
// Two executable 1 KiB grants form a 20-step loop. Exercise a hot pair
// in the presence of four colliding pairs, then fill and wrap the RX pool.
#define main firmware_main
#include "icebird.c"
#undef main

enum { START85=0x02100000, ALIAS85=0x02200000, STRIDE85=0x4008 };
static unsigned pairs85,digest85;

static void program85(unsigned offset)
{
    uint32_t *p=main_ram+(MIB+offset)/4;
    for (unsigned side=0;side<2;side++,p+=256) {
        for (unsigned r=0;r<9;++r) {
            unsigned imm=1+((offset/4+side*7+r)%255);
            p[r]=((r&1)?0xe2b00000:0xe2900000)|(r<<16)|(r<<12)|imm;
        }
        p[9]=0xea000000|(((side?-256u:256u)-11)&0xffffff);
    }
}

static void trial85(unsigned offset,unsigned mode)
{
    struct state85 { ARMState cpu; unsigned pc,op,priv; } want={0};
    for (unsigned fast=0;fast<2;++fast) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned r=0;r<15;++r) arm.reg[r]=(pairs85+31*r)*0x31415927u;
        arm.reg[15]=(START85+offset+8)|(mode&16 ? 0 : 0x0c000000|mode);
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(pairs85&15)<<28;
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps-before!=200 || arm.mode!=mode || arm.event ||
            PC!=START85+offset || current!=START85+offset+1024+36)
            fatal("Cache85 boundary mode=%x offset=%x pc=%08x\n",mode,offset,PC);
        struct state85 now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode};
        if (!fast) want=now;
        else if (memcmp(&now.cpu,&want.cpu,sizeof arm) || now.pc!=want.pc ||
                 now.op!=want.op || now.priv!=want.priv)
            fatal("Cache85 state mode=%x offset=%x i=%u\n",mode,offset,pairs85);
    }
    for (unsigned r=0;r<17;r++) digest85=digest85*31+arm.reg[r];
    digest85=digest85*31+current+last_op;
    ++pairs85;
}

static void pressure85(unsigned mode)
{
    rpc_reset_translations();
    for (unsigned i=0;i<5;++i) program85(STRIDE85*i);
    // Sample the first pair before filling the three other ways. The
    // fifth pair competes for both sets with the recently used anchor.
    for (unsigned i=0;i<512;++i) trial85(0,mode);
    for (unsigned i=1;i<=4;++i)
        for (unsigned j=0;j<2;++j) trial85(STRIDE85*i,mode);
    unsigned mark=rpc_batch.blocks;
    for (unsigned i=0;i<2;++i) trial85(0,mode);
    printf("Collision85 mode=%x anchor_rebuilds=%u\n",mode,rpc_batch.blocks-mark);
#if defined(RPC_CACHE85) && defined(RPC_REQUIRE_NATIVE)
    if (!rpc_batch.reuse85 || rpc_batch.blocks!=mark)
        fatal("Cache85 anchor replaced\n");
#endif
    // A surviving slot must still inspect changes made through aliases.
    rpc_write32(ALIAS85+1024,0xe2900055);
    trial85(0,mode);
    rpc_reset_translations();
    // Spread 16,384 distinct bodies over the RX pool (8 MiB or 4 MiB).
    for (unsigned i=0;i<8192;++i) program85((i/16)*2048+(i%16)*60);
    for (unsigned i=0;i<8192;++i) {
        unsigned off=(i/16)*2048+(i%16)*60;
        if (!(i%512))
            for (unsigned j=0;j<300;++j) trial85(off,mode);
        trial85(off,mode);
        trial85(off,mode);
    }
    // Return through surviving links and through stale links to reused
    // slots. Include patches on both sides of the grant boundary.
    for (unsigned i=0;i<8192;i+=32) {
        unsigned off=(i/16)*2048;
        rpc_write32(ALIAS85+off+((i&32)?1024:0),0xe2900077);
        trial85(off,mode);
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
    prog32=debugger_hook_active=watch_ram=1;
    arm_reset(CPUModel_SA110);
    rpc_batch.trace=0;
    cp_count=32;
    main_ram[START85>>20]=main_ram[ALIAS85>>20]=(RAM+MIB)|0xc02;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    pressure85(USER);
    pressure85(16|SUPERVISOR);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!rpc_batch.translated || !rpc_batch.blocks || !rpc_batch.evictions)
        fatal("Cache85 missing native activity\n");
#endif
#ifdef RPC_CACHE85
    printf("Cache85 builds=%u evictions=%u reuse=%u avoid=%u pool=%u\n",
           rpc_batch.blocks,rpc_batch.evictions,rpc_batch.reuse85,rpc_batch.avoid85,
           rpc_batch.pool85);
#ifdef RPC_REQUIRE_NATIVE
    if (!rpc_batch.avoid85 || !rpc_batch.pool85 || rpc_batch.pool85>rpc_batch.evictions)
        fatal("Cache85 missing page pressure\n");
#endif
#else
    printf("Cache baseline builds=%u evictions=%u\n",rpc_batch.blocks,rpc_batch.evictions);
#endif
    printf("PASS: %u cache pairs, conflicts, RX wrap and aliases digest=%08x\n",
           pairs85,digest85);
    free(image); free(main_ram); free(video);
    return 0;
}
