// SPDX-License-Identifier: GPL-2.0-only
// One-shot snapshot retry. Test the actual physical watch list and
// write grants on all hosts, plus published blocks on the A32 backend.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(x) do { if (!(x)) fatal("Rewatch check line %d: %s\n",__LINE__,#x); } while (0)
enum { EXEC=0x01000000, ALIAS=0x01400000, OTHER=0x01800000,
       RAM_A=RAM+MIB, RAM_B=RAM+2*MIB, PAGE=MIB/1024, START=0x300 };
static void aliases(unsigned direct)
{
    for (unsigned bank=0;bank<2;++bank) {
        mem_set_privilege(bank);
        if (direct) {
            rpc_write32(ALIAS+16,42);
            rpc_write32(OTHER+20,43);
        }
        REQUIRE(!!rpc_scalar(ALIAS,2)==direct && !!rpc_scalar(OTHER,2)==direct);
    }
}

static void hint(unsigned start,unsigned n,uint32_t va,const uint32_t *base)
{
    for (unsigned i=start;i<start+n;++i)
        probe_target(i,rpc_tag(va),va+8,(uintptr_t)base);
}

static void exercise(void)
{
    const uint32_t *a=main_ram+MIB/4, *trusted=NULL;
    struct rpc_watch w={0};
    uint32_t original[256];
    for (unsigned i=0;i<256;i++) original[i]=0x12340000u|i;
    memcpy(main_ram+MIB/4,original,sizeof original);
    memcpy(main_ram+2*MIB/4,original,sizeof original);
    // Pipeline carry through the 1 KiB boundary must not alias the next
    // grant. The 26-bit status bits never form part of the virtual page.
    for (unsigned bank=0;bank<2;bank++) {
        mem_set_privilege(bank);
        REQUIRE(rpc_fetch_page(EXEC)==a);
        for (unsigned i=0;i<256;i++) {
            uint32_t key=rpc_tag(EXEC)|4*i;
            probe_target(i,rpc_tag(EXEC),0x84000003u|((EXEC+4*i)+8),(uintptr_t)a);
            REQUIRE(probe_targets[i].key==key && probe_backing(key,(uintptr_t)a)==a);
            REQUIRE(!probe_backing(key,(uintptr_t)a+1024));
            REQUIRE(!probe_backing(key&~2u,(uintptr_t)a));
        }
    }
    probe_target(REWATCH_SAMPLES,0,0,0);
    uint32_t key=rpc_tag(EXEC);
    table_used[PAGE]=1;
    REQUIRE(!probe_backing(key,(uintptr_t)a));
    table_used[PAGE]=0;
    rpc_batch.done=1;
    REQUIRE(!probe_backing(key,(uintptr_t)a));
    rpc_batch.done=0;
    rpc_stream_active=1;
    REQUIRE(!probe_backing(key,(uintptr_t)a));
    rpc_stream_active=0;
    rpc_write32(RAM+(EXEC>>20)*4,RAM_B|0xc02);
    REQUIRE(!probe_backing(key,(uintptr_t)a));
    REQUIRE(rpc_fetch_page(EXEC)==a+MIB/4);
    REQUIRE(!probe_backing(key,(uintptr_t)a));
    rpc_write32(RAM+(EXEC>>20)*4,RAM_A|0xc02);
    REQUIRE(rpc_fetch_page(EXEC)==a);
    for (unsigned i=0;i<256;i++) {
        unsigned n=(256-i)<24 ? 256-i : 24;
        rpc_watch_linear(&w,a,&trusted);
        REQUIRE(trusted==a);
        rpc_write32(ALIAS+4*i,original[i]^1);
        REQUIRE(!trusted && !watched[PAGE]);
        REQUIRE(!rpc_retry_snapshot(&w,&trusted,a,original+i,i,n,1));
        rpc_write32(OTHER+4*i,original[i]);
        REQUIRE(!rpc_retry_snapshot(&w,&trusted,a+MIB/4,original+i,i,n,1));
        REQUIRE(!rpc_retry_snapshot(&w,&trusted,a,original+i,256,n,1));
        REQUIRE(!rpc_retry_snapshot(&w,&trusted,a,original+i,i,0,1));
        REQUIRE(rpc_retry_snapshot(&w,&trusted,a,original+i,i,n,0));
        REQUIRE(!trusted && !watched[PAGE]);
        table_used[PAGE]=1;
        REQUIRE(!rpc_retry_snapshot(&w,&trusted,a,original+i,i,n,1));
        table_used[PAGE]=0;
        REQUIRE(rpc_retry_snapshot(&w,&trusted,a,original+i,i,n,1));
        REQUIRE(trusted==a && !w.retry && watched[PAGE]==&w);
        REQUIRE(!rpc_retry_snapshot(&w,&trusted,a,original+i,i,n,1));
        // A trailing byte anywhere in the complete body revokes trust.
        unsigned last=i+n-1;
        rpc_write8(OTHER+4*last+3,0);
        REQUIRE(!trusted && !watched[PAGE]);
        rpc_write32(ALIAS+4*last,original[last]);
    }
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
    exercise();
    const uint32_t code[]={0xe2800001,0xe0211000,0xe2822003,0xe1a0f00a};
    for (unsigned i=0;i<4;i++) rpc_write32(ALIAS+START+4*i,code[i]);
    arm.reg[15]=(arm.reg[10]=EXEC+START)+8;
    arm.reg[0]=0;
    for (unsigned i=0;i<48;i++) REQUIRE(arm_exec()==200 && !arm.event);
    REQUIRE(arm.reg[0]==48*50 && PC==EXEC+START);
    const uint32_t *a=main_ram+MIB/4;
    unsigned builds=rpc_batch.blocks;
    rpc_write32(ALIAS+START,code[0]);
    REQUIRE(!watched[PAGE]);
    aliases(1);
    REQUIRE(rpc_fetch_page(EXEC)==a);
    setenv("RISCPC_REWATCH","0",1);
    hint(0,12,EXEC+START,a);
    REQUIRE(!probe_rewatch(12) && !watched[PAGE]);
    unsetenv("RISCPC_REWATCH");
    hint(0,REWATCH_MIN-1,EXEC+START,a);
    REQUIRE(!probe_rewatch(REWATCH_MIN-1));
    hint(0,REWATCH_SAMPLES,EXEC+START,a);
    unsigned armed=probe_rewatch(REWATCH_SAMPLES+1);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    REQUIRE(armed==1 && watched[PAGE] && builds);
    aliases(0);
    for (unsigned i=0;i<8;i++) REQUIRE(arm_exec()==200 && PC==EXEC+START);
    REQUIRE(arm.reg[0]==56*50 && rpc_batch.blocks==builds);
#else
    (void)armed; (void)builds;
#endif
    rpc_write8(OTHER+START,7);
    REQUIRE(!watched[PAGE]);
    unsigned before=arm.reg[0];
    REQUIRE(arm_exec()==200 && PC==EXEC+START && arm.reg[0]==before+50*7);
    puts("PASS: desktop snapshot retry, bounds, 512 hints, aliases, remap, code patch and opt-out");
    free(image); free(main_ram); free(video);
    return 0;
}
