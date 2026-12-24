// SPDX-License-Identifier: GPL-2.0-only
// A second store grant must not survive code publication, page table
// discovery, a mode change, or a switch to an incompatible address space.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(c) do { if (!(c)) fatal("Write permission test %d: %s\n",__LINE__,#c); } while (0)
static void pairs(void)
{
    enum { A=RAM+4*MIB, B=A^0x41000u };
    for (unsigned bank=0;bank<2;bank++) {
        mem_set_privilege(bank);
        for (unsigned i=0;i<256;i++) {
            unsigned a=A+(i<<10), b=a^0x41000u;
            struct mapping *m=rpc_entry(a,2), *w=rpc_entry(a,RPC_WRITE_WAY);
            REQUIRE(m==rpc_entry(b,2));
            rpc_write32(a,i);
            rpc_write32(b,~i);
            REQUIRE(w->tag==rpc_tag(a) && w->base==word(a,1));
            REQUIRE(m->tag==rpc_tag(b) && m->base==word(b,1));
            REQUIRE(mapped_pa[bank][RPC_WRITE_WAY][w-mappings[RPC_WRITE_WAY]]==a);
            for (unsigned off=0;off<1024;off++) {
                uint32_t va=(off&1 ? a:b)+off, pa=0;
                REQUIRE(mapped_word(va,2,&pa)==word(va,1) && pa==va);
                REQUIRE(m->tag==rpc_tag(va));
                REQUIRE(w->tag==rpc_tag(off&1 ? b:a));
            }
        }
        rpc_write32(B,9); // A is now the victim
        REQUIRE(rpc_entry(A,RPC_WRITE_WAY)->tag==rpc_tag(A));
    }
    const uint32_t *trusted=NULL;
    struct rpc_watch watch={0};
    rpc_watch_linear(&watch,word(A,1),&trusted);
    REQUIRE(trusted);
    for (unsigned bank=0;bank<2;bank++) {
        mem_set_privilege(bank);
        REQUIRE(!rpc_entry(A,RPC_WRITE_WAY)->tag);
        REQUIRE(!rpc_scalar(A,2) && rpc_scalar(B,2));
    }
    rpc_write8(A,1);
    REQUIRE(!trusted);
    rpc_write32(A,2); rpc_write32(B,3);
    REQUIRE(rpc_entry(A,RPC_WRITE_WAY)->tag==rpc_tag(A));
    descriptor(A,0);
    REQUIRE(!rpc_entry(A,RPC_WRITE_WAY)->tag && table_used[backing_page(A)]);
    rpc_write32(A,4);
    REQUIRE(!table_used[backing_page(A)] && !rpc_scalar(B,2));
    rpc_write32(A,5); rpc_write32(B,6);
    rpc_stream_mode(0);
    REQUIRE(!rpc_entry(A,RPC_WRITE_WAY)->tag);
    rpc_write32(A,7); rpc_write32(B,8);
    REQUIRE(!rpc_entry(A,RPC_WRITE_WAY)->tag);
    rpc_stream_mode(1);
}
static void samples(void)
{
    enum { A=RAM+4*MIB, B=A^0x41000u, CODE=RAM+MIB, OP=0xe5883000 };
    unsigned before=translations[2], fsr=sysreg[5], far=sysreg[6];
    arm.reg[8]=A;
    rpc_sample_store(CODE,OP,1);
    REQUIRE(store_stats.count[RPC_ST_RAM_MISS]==1 && !rpc_entry(A,2)->tag);
    REQUIRE(before==translations[2]);
    rpc_write32(B,6);
    rpc_sample_store(CODE,OP,1);
    REQUIRE(store_stats.count[RPC_ST_CONFLICT]==1 && rpc_scalar(B,2));
    rpc_entry(CODE,0)->base=word(CODE,0);
    rpc_entry(CODE,0)->tag=rpc_tag(CODE);
    arm.reg[8]=CODE;
    rpc_sample_store(CODE,OP,1);
    REQUIRE(store_stats.count[RPC_ST_ALIAS]==1);
    arm.reg[8]=VRAM+6*MIB;
    rpc_sample_store(CODE,OP,1);
    REQUIRE(store_stats.count[RPC_ST_VRAM]==1 && !vram_writes);
    arm.reg[8]=0x03200000;
    rpc_sample_store(CODE,OP,1);
    REQUIRE(store_stats.count[RPC_ST_OTHER]==1);
    REQUIRE(fsr==sysreg[5] && far==sysreg[6]);
    arm.reg[8]=B;
    descriptor(B,0);
    rpc_sample_store(CODE,OP,1);
    REQUIRE(store_stats.count[RPC_ST_TABLE]==1);
    struct rpc_watch watch={0};
    const uint32_t *trusted=NULL;
    rpc_watch_linear(&watch,word(A,1),&trusted);
    arm.reg[8]=A;
    rpc_sample_store(CODE,OP,1);
    REQUIRE(store_stats.count[RPC_ST_WATCH]==1 && trusted);
    rpc_unlink(&watch);
    for (unsigned i=0;i<80;i++) rpc_sample_store(CODE+4*i,OP,0);
    REQUIRE(store_stats.used==64 && store_stats.overflow && store_stats.single==7);
    REQUIRE(store_stats.samples==87);
    store_report(0,0);
}
static void live_patch(void)
{
    enum { A=RAM+6*MIB, B=A^0x41000u };
    // Alias with a valid secondary store grant. Patch the immediately
    // following instruction. A false hit must never execute stale code.
    watch_ram=0;
    rpc_stream_mode(0);
    rpc_stream_mode(1);
    updatemode(0x13);
    arm.reg[16]=0xd3;
    rpc_write32(A,0xe2800001);   // ADD r0,r0,#1
    rpc_write32(A+4,0xe5883000); // STR r3,[r8]
    rpc_write32(A+8,0xe2811001); // ADD r1,r1,#1
    rpc_write32(A+12,0xeafffffb);
    rpc_write32(B,99);
    arm.reg[8]=A+8;
    arm.reg[15]=A+8;
    arm.reg[0]=arm.reg[1]=0;
    for (unsigned i=0;i<128;i++) {
        arm.reg[3]=0xe2811000|(i%7+1);
        unsigned prev=arm.reg[1];
        REQUIRE(arm_exec()==200 && PC==A && current==A+12 && !arm.event);
        REQUIRE(arm.reg[1]==prev+50*(i%7+1) && arm.reg[0]==50*(i+1));
        REQUIRE(rpc_read32(B)==99);
    }
}
int main(void)
{
    main_ram=calloc(1,128*MIB); image=calloc(1,ROM_WINDOW); video=calloc(1,2*MIB);
    REQUIRE(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=watch_ram=1;
    arm_reset(CPUModel_SA110); rpc_batch.trace=0; cp_count=32;
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    rpc_stream_mode(1);
    pairs();
    samples();
    live_patch();
    puts("PASS: 524288 store offsets, both privilege banks, code and table revocation, probes and self-patching");
    free(image);free(main_ram);free(video);
    return 0;
}
