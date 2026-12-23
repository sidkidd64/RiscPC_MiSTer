// SPDX-License-Identifier: GPL-2.0-only
// Change host policy between slices of a running SA-110 program. The
// guest can still have pending masked events and writable aliases.
#define main firmware_main
#include "icebird.c"
#undef main
#define CHECK(c) do { if (!(c)) fatal("Switch failed at %d: %s\n",__LINE__,#c); } while (0)
enum { EXEC=0x01000000, MIRROR=0x01400000, A=0x01810000, B=A^0x41000 };
static void run(unsigned add)
{
    unsigned n=rpc_batch.translated;
    for (unsigned j=0;j<40;j++) {
        unsigned old=arm.reg[0];
        unsigned long long s=steps;
        CHECK(arm_exec()==200 && steps==s+200);
        CHECK(PC==EXEC && current==EXEC+12 && arm.reg[0]==old+50*add);
        CHECK(arm.reg[1]==0xab1234 && arm.reg[2]==0xcd4567 && arm.event);
    }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    CHECK(rpc_batch.translated-n>2000 && watched[MIB>>10]);
#else
    (void)n;
#endif
}
int main(void)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    CHECK(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=watch_ram=1;
    arm_reset(CPUModel_SA110); updatemode(0x13);
    arm.reg[16]=0xd3; arm.reg[15]=EXEC+8;
    arm.reg[8]=A; arm.reg[9]=B;
    rpc_batch.trace=0; cp_count=32;
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    main_ram[EXEC>>20]=main_ram[MIRROR>>20]=(RAM+MIB)|0xc02;
    main_ram[A>>20]=(RAM+2*MIB)|0xc02;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_write32(A,0xab1234); rpc_write32(B,0xcd4567);
    rpc_write32(MIRROR,0xe2800001);   // ADD r0,r0,#1
    rpc_write32(MIRROR+4,0xe5981000); // LDR r1,[r8]
    rpc_write32(MIRROR+8,0xe5992000); // LDR r2,[r9]
    rpc_write32(MIRROR+12,0xeafffffb);// B start
    bank_a.mask=bank_a.status=0x20;
    sync_lines();
    unsigned add=1;
    for (unsigned i=0;i<32;i++) {
        run(add);
        for (int priv=0;priv<=1;priv++) {
            mem_set_privilege(priv);
            CHECK(rpc_read32(A)==0xab1234 && rpc_read32(B)==0xcd4567);
            CHECK(rpc_scalar(B,1));
#ifdef RPC_READ_WAY
            CHECK((rpc_entry(A,RPC_READ_WAY)->tag==rpc_tag(A))==!rpc_stream_active);
#endif
        }
        ARMState before;
        memcpy(&before,&arm,sizeof arm);
        unsigned long long count=steps;
        rpc_stream_mode(i&1);
        CHECK(rpc_scalar(B,1)); // same policy must not evict
        rpc_stream_mode(!(i&1));
        CHECK(!memcmp(&arm,&before,sizeof arm) && steps==count);
        CHECK(!watched[MIB>>10] && pccache==UINT32_MAX);
        for (int priv=0;priv<=1;priv++) {
            mem_set_privilege(priv);
            CHECK(!rpc_scalar(A,1) && !rpc_scalar(B,1) && !rpc_scalar(EXEC,0));
#ifdef RPC_READ_WAY
            CHECK(!rpc_entry(A,RPC_READ_WAY)->tag);
#endif
        }
        add=i+2;
        rpc_write8(MIRROR,add);
        CHECK(rpc_scalar(MIRROR,2) && rpc_read32(EXEC)==(0xe2800000|add));
    }
    run(add);
    CHECK(!rpc_stream_active);
    puts("PASS: 32 live policy changes, held IRQ, two privilege banks and code patches");
    free(image); free(main_ram); free(video);
    return 0;
}
