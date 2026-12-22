// SPDX-License-Identifier: GPL-2.0-only
// Execute identical guest bytes with the pinned RPCEmu decoders. No OS ROM.
#define main firmware_main
#include "icebird.c"
#undef main
#define CHECK(c) do { if (!(c)) fatal("Model check line %d: %s\n",__LINE__,#c); } while (0)

static void trial(const char *name, uint32_t id, uint32_t ctrl)
{
    int v4 = id == 0x4401a102;
    rpc_batch = (struct rpc_batch){.trace=1};
    CHECK(!rpc_select_cpu(name));
    CHECK(rpc_batch.reference == !v4);
    rpc_reset_cpu();
    CHECK(arm.arch_v4 == v4 && arm.abort_base_restored == v4);
    CHECK(arm.stm_writeback_at_end == v4 && arm.r15_diff == (v4 ? 0 : 4));
    CHECK(prog32 == v4 && arm.mode == SUPERVISOR);
    arm.reg[2]=0x70;
    arm.reg[6]=RAM;
    arm.reg[7]=RAM+16;
    memset(main_ram,0,16);
    main_ram[4]=0xabcda55a;
    CHECK(arm_exec()==200 && PC==0x5c && arm.mode==SUPERVISOR);
    CHECK(arm.reg[4]==id && arm.reg[1]==ctrl);
    CHECK(arm.reg[8]==(v4 ? 0x4c : 0x0c00004f)); // exception LR with/without PSR
    CHECK(arm.reg[3]==0x70 && prog32);
    CHECK(arm.reg[6]==RAM+12 && main_ram[1]==(v4 ? RAM : RAM+12));
    CHECK(main_ram[2]==(v4 ? 0x0c00005f : 0x0c000063)); // STM PC
    CHECK(arm.reg[11]==(v4 ? 0xa55a : RAM+16)); // v3 fallback, not LDRH
    if (!v4) CHECK(!rpc_batch.accelerated && !rpc_batch.translated);

    // Check a live ROM section mapping and both forms of TLB flush.
    const uint32_t va=0x03800000;
    main_ram[va>>20]=0xc02;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,id==0x41007100 ? 0x67d : 0x71);
    if (id==0x41007100) CHECK(sysreg[1]==0x67d);
    for (unsigned reg=5;reg<=6;reg++) {
        sysreg[reg]=0x1234;
        CHECK(mem_read32(va)==image[0] && rpc_entry(va,1)->tag);
        pccache=va>>10;
        cp15_write(0xee000f10 | (reg<<16),0x5678);
        CHECK(sysreg[reg]==(v4 ? 0x5678 : 0x1234));
        CHECK(!!rpc_entry(va,1)->tag==v4);
        if (v4) cp15_write(0xee080f17,0);
        CHECK(pccache==UINT32_MAX && !rpc_entry(va,1)->tag);
    }
    updatemode(0x13);
    cp15_write(0xee010f10,ctrl);
    CHECK(!mmu && prog32==v4 && arm.mode==(v4 ? 0x13 : 3));
    CHECK(cp15_read(0xee110f10)==ctrl);
}
int main(void)
{
    image=calloc(1,ROM_WINDOW);
    main_ram=calloc(1,128*MIB);
    CHECK(image && main_ram);
    memset(slow,0xff,sizeof slow);
    arm_init();
    debugger_hook_active=1;
    image[0]=0xea00000e; // B 0x40
    image[2]=0xe1a0800e; // MOV r8,lr
    image[3]=0xe1b0f00e; // MOVS pc,lr
    image[16]=0xee104f10; // MRC p15,0,r4,c0,c0
    image[17]=0xee111f10; // MRC p15,0,r1,c1,c0
    image[18]=0xef000000; // SWI 0
    image[19]=0xee012f10; // MCR p15,0,r2,c1,c0
    image[20]=0xee113f10; // MRC p15,0,r3,c1,c0
    image[21]=0xe8a68041; // STMIA r6!,{r0,r6,pc}
    // Reserved encoding on v3. Check RPCEmu's register-operation fallback
    // without assuming that unpredictable behaviour on physical hardware.
    image[22]=0xe1d7b0b0; // LDRH r11,[r7] on v4
    image[23]=0xeafffffe; // B .
    trial(NULL,0x4401a102,0x70);
    trial("ARM610",0x41560610,0);
    trial("ARM710",0x41007100,0x40);
    trial("SA110",0x4401a102,0x70);
    CHECK(rpc_select_cpu("ARM810") && rpc_select_cpu(""));
    rpc_batch.old_burst=1;
    CHECK(rpc_select_cpu("ARM610"));
    rpc_batch.old_burst=0;
    rpc_batch.no_native=1;
    CHECK(rpc_select_cpu("ARM710"));
    puts("PASS: SA110, ARM610 and ARM710 reset, 26/32-bit SWI, STM, LDRH and CP15 TLB semantics");
    free(image); free(main_ram);
}
