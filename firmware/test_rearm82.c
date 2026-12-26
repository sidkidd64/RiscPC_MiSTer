// SPDX-License-Identifier: GPL-2.0-only
// Stream-mode code and workspace share a page. B is reached by the A32
// linker, never by the ordinary C lookup after the initial warm-up.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(x) do { if (!(x)) fatal("Rearm82 line %d: %s\n",__LINE__,#x); } while (0)
enum { EXEC=0x01000000, ALIAS=0x01400000, OTHER=0x01800000,
       RAM_A=RAM+MIB, PAGE=MIB/1024+1, A=0x100, B=0x748, DATA=0x440 };

// Install both primary and secondary write permissions to the same
// physical page in each bank. XOR folding makes COLLIDE replace ALIAS.
enum { COLLIDE=ALIAS^0x41000 };
static void aliases82(int grant)
{
    for (unsigned bank=0;bank<2;bank++) {
        mem_set_privilege(bank);
        unsigned i=rpc_entry(ALIAS+DATA,2)-mappings[2];
        REQUIRE(rpc_entry(COLLIDE+DATA,2)==mappings[2]+i);
        if (grant) {
            rpc_write32(ALIAS+DATA,42);
            rpc_write32(COLLIDE+DATA,11);
            rpc_write32(OTHER+DATA,23);
        }
        REQUIRE(rpc_scalar(COLLIDE+DATA,2)); // unrelated physical page
        REQUIRE(!!rpc_scalar(OTHER+DATA,2)==grant);
        REQUIRE((mappings[RPC_WRITE_WAY][i].tag==rpc_tag(ALIAS+DATA))==grant);
    }
}

static void busy82(void)
{
    REQUIRE(watched[PAGE]);
    unsigned before=rpc_batch.watch_busy;
    for (unsigned i=0;i<3;i++) rpc_write32(ALIAS+DATA+i*4,i+1);
    REQUIRE(!watched[PAGE] && rpc_batch.watch_busy==before+1);
}

static void run82(unsigned slices,unsigned delta)
{
    unsigned before=arm.reg[0];
    for (unsigned i=0;i<slices;i++) {
        REQUIRE(arm_exec()==200 && !arm.event && PC==EXEC+A);
        before+=delta*25;
        REQUIRE(arm.reg[0]==before);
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
    rpc_stream_mode(1);
    const uint32_t first[]={0xe2811001,0xe0222001,0xe2833003,0xe1a0f00a};
    const uint32_t second[]={0xe2800001,0xe0244000,0xe2855003,0xe1a0f00b};
    for (unsigned i=0;i<4;i++) {
        rpc_write32(ALIAS+A+4*i,first[i]);
        rpc_write32(ALIAS+B+4*i,second[i]);
    }
    arm.reg[15]=(arm.reg[11]=EXEC+A)+8;
    arm.reg[10]=EXEC+B;
    arm.reg[0]=0;
    run82(64,1);
    busy82();
    aliases82(1);
    unsigned dropped=rpc_trace80.untrusted, samples=rpc_trace80.samples;
    unsigned builds=rpc_batch.blocks;
    run82(4096,1);
    printf("warm samples=%u unwatched=%u builds=%u delta=%u\n",rpc_trace80.samples-samples,
           rpc_trace80.untrusted-dropped,builds,rpc_batch.blocks-builds);
#if defined(RPC_V82) && !defined(RPC_NO_REARM82)
    REQUIRE(rpc_trace80.tried82==1 && rpc_trace80.armed82==1 && watched[PAGE]);
    REQUIRE(rpc_trace80.observed82>=4 && rpc_trace80.observed82<200);
    REQUIRE(!rpc_trace80.rejected82 && !rpc_trace80.remap82);
    REQUIRE(rpc_batch.blocks==builds);
    aliases82(0);
    // A second burst spends no more scans of the two grant banks.
    busy82();
    run82(2048,1);
    REQUIRE(!watched[PAGE] && rpc_trace80.spent82 && rpc_trace80.tried82==1);
    // A word-for-word identical remap is allowed to run via snapshots,
    // but cannot inherit the original physical grant.
    for (unsigned i=0;i<4;i++) {
        main_ram[(2*MIB+A)/4+i]=first[i];
        main_ram[(2*MIB+B)/4+i]=second[i];
    }
    rpc_stream_mode(0);
    rpc_stream_mode(1);
    run82(64,1);
    busy82();
    rpc_write32(RAM+(EXEC>>20)*4,(RAM+2*MIB)|0xc02);
    run82(2048,1);
    REQUIRE(rpc_trace80.remap82==1 && !watched[PAGE] && !watched[PAGE+MIB/1024]);
    rpc_write32(RAM+(EXEC>>20)*4,RAM_A|0xc02);

    // A page-table marker rejects the attempt even without any opcode change.
    rpc_stream_mode(0);
    rpc_stream_mode(1);
    run82(64,1);
    busy82();
    table_used[PAGE]=1;
    run82(2048,1);
    REQUIRE(rpc_trace80.rejected82==1 && !watched[PAGE]);
    table_used[PAGE]=0;

    // The full reset on a policy change starts a fresh observation period.
    rpc_stream_mode(0);
    rpc_stream_mode(1);
    run82(64,1);
    busy82();
    run82(2048,1);
    REQUIRE(rpc_trace80.tried82==4 && rpc_trace80.armed82==2 && watched[PAGE]);
#else
    run82(2048+3*(64+2048),1);
#endif
    // A late byte store through a different alias must immediately change
    // the next execution. No stale full body or prefix may be entered.
    rpc_write8(OTHER+B,7);
    REQUIRE(!watched[PAGE]);
    run82(32,7);
    printf("PASS: stream rearm, alias patch, digest=%08x\n",arm.reg[0]^arm.reg[2]^arm.reg[4]);
    free(image); free(main_ram); free(video);
    return 0;
}
