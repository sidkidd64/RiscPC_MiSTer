// SPDX-License-Identifier: GPL-2.0-only
// Test physical watch coverage, alias writes and replacement of live code.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(x) do { if (!(x)) fatal("Watch81 line %d: %s\n",__LINE__,#x); } while (0)
enum { EXEC=0x01000000, ALIAS=0x01400000, OTHER=0x01800000,
       RAM_A=RAM+MIB, PAGE=MIB/1024, START=0x300 };
static void aliases81(void)
{
    const uint32_t *a=main_ram+MIB/4,*t=NULL,*u=NULL;
    struct rpc_watch w={0},z={0};
    for (unsigned i=0;i<32;i++) {
        unsigned offset=i*32;
        rpc_batch.completed=0xffffff80ULL;
        rpc_watch_linear(&w,a,&t);
        rpc_watch_regions(&w,rpc_watch_bit(offset));
        rpc_watch_linear(&z,a,&u);
        rpc_watch_regions(&z,rpc_watch_bit(offset^32));
        REQUIRE(u==a && t==a);
        for (unsigned k=0;k<8;k++) {
            rpc_write32(ALIAS+(offset^64),k+37);
            REQUIRE(a[(offset^64)/4]==k+37 && !rpc_scalar(ALIAS+(offset^64),2));
            REQUIRE(t && u);
            rpc_batch.completed+=200;
        }
        // Touch the last byte in either covered sector.
        rpc_write8(OTHER+(offset^(i&1 ? 32 : 0))+31,17);
        REQUIRE(!t && !u && !watched[PAGE]);
    }
    rpc_watch_linear(&w,a,&t);
    rpc_watch_regions(&w,1);
    unsigned busy=rpc_batch.watch_busy;
    rpc_write8(OTHER+32,77);
    rpc_write32(ALIAS+36,123);
    REQUIRE(t && !rpc_scalar(OTHER+32,2) && !rpc_scalar(ALIAS+36,2));
    rpc_write8(OTHER+40,0);
    REQUIRE(!t && rpc_batch.watch_busy==busy+1);
    rpc_watch_linear(&w,a,&t);
    rpc_watch_regions(&w,1);
    REQUIRE(t);
    table_used[PAGE]=1;
    rpc_write32(ALIAS+64,7);
    REQUIRE(!t && !table_used[PAGE]);
}
int main(void)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    REQUIRE(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=1;
    arm_reset(CPUModel_SA110); updatemode(0x13); arm.reg[16]=0xd3;
    rpc_batch.trace=0; cp_count=32; rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    main_ram[RAM>>20]=RAM|0xc02;
    main_ram[EXEC>>20]=main_ram[ALIAS>>20]=main_ram[OTHER>>20]=RAM_A|0xc02;
    cp15_write(0xee020f10,RAM); cp15_write(0xee030f10,1); cp15_write(0xee010f10,0x127d);
    watch_ram=1;
    rpc_stream_mode(1);
#if defined(RPC_V81) && !defined(RPC_NO_WATCH81)
    aliases81();
#else
    (void)aliases81;
#endif
    const uint32_t code[]={0xe2800001,0xe0211000,0xe2822003,0xe1a0f00a};
    for (unsigned i=0;i<4;i++) rpc_write32(ALIAS+START+4*i,code[i]);
    arm.reg[15]=(arm.reg[10]=EXEC+START)+8;
    arm.reg[0]=0;
    for (unsigned i=0;i<48;i++) REQUIRE(arm_exec()==200 && !arm.event);
    REQUIRE(arm.reg[0]==48*50 && PC==EXEC+START);
    unsigned before=rpc_batch.watch_kept, dropped=rpc_batch.unwatch;
    for (unsigned i=0;i<1024;i++) {
        rpc_write32(ALIAS+64,i);
        REQUIRE(arm_exec()==200 && !arm.event && PC==EXEC+START);
    }
    REQUIRE(arm.reg[0]==1072*50);
#if defined(RPC_V81) && !defined(RPC_NO_WATCH81)
    REQUIRE(watched[PAGE] && rpc_batch.watch_kept==before+1024 && rpc_batch.unwatch==dropped);
#endif
    rpc_write8(OTHER+START,7);
    REQUIRE(!watched[PAGE]);
    REQUIRE(arm_exec()==200 && PC==EXEC+START && arm.reg[0]==1072*50+350);
    printf("PASS: live alias, data=1024 kept=%u revoked=%u r0=%u\n",
           rpc_batch.watch_kept-before,rpc_batch.unwatch-dropped,arm.reg[0]);
    free(image); free(main_ram); free(video);
    return 0;
}
