// SPDX-License-Identifier: GPL-2.0-only
// No ROM or drive required. A mutable 1 KiB physical page is both mapped
// at multiple VAs and remapped beneath already linked code.
#define main firmware_main
#include "icebird.c"
#undef main

enum { CODE=0x01000000, ALIAS=0x01400000, OTHER=0x01800000,
       RAM_A=RAM+MIB, RAM_B=RAM+2*MIB, ENTRY=0x300, LAST=0x3fc };
#define CHECK(c) do { if (!(c)) fatal("Code watch failed at %d: %s\n",__LINE__,#c); } while (0)
static void run_page(unsigned va, unsigned delta, unsigned repeats)
{
    arm.reg[15]=(arm.reg[15]&~arm.r15_mask)|(va+ENTRY+8);
    arm.reg[0]=0;
    for (unsigned j=0;j<repeats;j++) {
        unsigned long long before=steps;
        CHECK(arm_exec()==200 && steps==before+200 && !arm.event);
        CHECK(arm.reg[0]==(j+1)*50*delta);
        CHECK(PC==va+ENTRY && current==va+LAST && last_op==0xeaffffbf);
    }
}
int main(void)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    CHECK(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=1;
    arm_reset(CPUModel_SA110);
    updatemode(0x13);
    arm.reg[16]=0xd3;
    rpc_batch.trace=0; cp_count=32;
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    main_ram[RAM>>20]=RAM|0xc02;
    main_ram[CODE>>20]=main_ram[ALIAS>>20]=main_ram[OTHER>>20]=RAM_A|0xc02;
    // A three-instruction body and a one-instruction return at the very
    // last word in the same grant. No fallthrough into the next page.
    for (unsigned p=1;p<=2;p++) {
        uint32_t *ram=main_ram+p*MIB/4;
        ram[ENTRY/4]=0xe2800000|p; // ADD r0,r0,#p
        ram[ENTRY/4+1]=0xe2211001; // EOR r1,r1,#1
        ram[ENTRY/4+2]=0xea00003b; // B +0x3fc
        ram[LAST/4]=0xeaffffbf;    // B +0x300
    }
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    watch_ram=1;
    rpc_write32(CODE,42); rpc_write32(ALIAS+4,43);
    CHECK(rpc_scalar(CODE,2) && rpc_scalar(ALIAS,2));
    run_page(CODE,1,32);
    run_page(ALIAS,1,32);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    CHECK(rpc_batch.watches>=4 && rpc_batch.chains>=2000);
    CHECK(!rpc_scalar(CODE,2) && !rpc_scalar(ALIAS,2));
    CHECK(!rpc_multiple(0xe8820003,ALIAS+ENTRY,0));
#endif
    // A fresh data alias must be tracked too, even with no previous grant.
    rpc_write8(OTHER+ENTRY,3);
    CHECK(!watched[MIB>>10]);
    run_page(CODE,3,32);
    run_page(ALIAS,3,32);
    // Word and STM updates hit different aliases of physical page A.
    rpc_write32(ALIAS+ENTRY,0xe2800004);
    run_page(CODE,4,32);
    arm.reg[0]=0xe2800005;
    arm.reg[1]=0xe2211001;
    arm_store_multiple(0xe8820003,OTHER+ENTRY,0);
    run_page(ALIAS,5,32);
    run_page(CODE,5,32);
    // Same VA, different backing. Previously linked code must leave.
    rpc_write32(RAM+(CODE>>20)*4,RAM_B|0xc02);
    run_page(CODE,2,32);
    run_page(ALIAS,5,32);
    rpc_write8(ALIAS+ENTRY,6);
    run_page(CODE,2,32);
    run_page(ALIAS,6,32);
    rpc_write8(CODE+ENTRY,7);
    run_page(CODE,7,32);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    CHECK(rpc_batch.unwatch>=5 && rpc_batch.modified>=5);
#endif
    printf("PASS: RAM watches=%u revoked=%u, linked veneers, remap, byte/word/STM aliases, chains=%u\n",
           rpc_batch.watches,rpc_batch.unwatch,rpc_batch.chains);
    free(image);free(main_ram);free(video);
    return 0;
}
