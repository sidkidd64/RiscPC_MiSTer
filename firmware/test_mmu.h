// SPDX-License-Identifier: GPL-2.0-only
// Last stage of --selftest only. Reuses the synthetic ROM, RAM and VRAM.
static void mmu_selftest(void)
{
#define MMU_CHECK(c) do { if (!(c)) fatal("MMU self-test failed: %s\n", #c); } while (0)
    const unsigned long long before = steps;
    const uint32_t va = 0x03800000, l1 = RAM + 4 * (va >> 20);
    const uint32_t l2 = RAM + 0x4000, data = RAM + 0xa000;
    mem_set_privilege(1);
    image[0] = 42;
    image[MIB/4] = 43;
    main_ram[RAM >> 20] = RAM | 0xc02; // identity map the translation tables
    main_ram[va >> 20] = 0xc02;
    cp15_write(0xee020f10, RAM);
    cp15_write(0xee030f10, 1);
    cp15_write(0xee010f10, 0x71);
    MMU_CHECK(*getpccache(va) == 42 && mem_read32(va) == 42);
    mem_write8(l1 + 2, 0x10); // change section with a byte store
    MMU_CHECK(*getpccache(va) == 43 && mem_read32(va) == 43);

    // Two quarters of a small page, AP=3 then AP=1. A privileged fill
    // must not give a user fetch permission to the neighbouring quarter.
    mem_write32(l1, l2 | 1);
    mem_write32(l2, data | 0x72);
    mem_write32(va, 17);
    MMU_CHECK(*getpccache(va) == 17);
    mem_write8(data, 24);
    MMU_CHECK(*getpccache(va) == 24); // modified code via a physical alias
    mem_write8(va + 1024, 19);
    MMU_CHECK(*getpccache(va + 1024) == 19);
    uint32_t privileged = rpc_entry(va, 0)->tag;
    mem_set_privilege(0);
    MMU_CHECK(*getpccache(va) == 24 && rpc_entry(va, 0)->tag != privileged);
    MMU_CHECK(physical(va + 1024, PEEK) == UINT32_MAX);
    mem_set_privilege(1);

    // Execute across AP quarters. Keep both 26-bit mode and PSR intact.
    arm.reg[15] = (arm.reg[15] & ~arm.r15_mask) | (va + 1020 + 8);
    arm.reg[10] = 0;
    mem_write32(va + 1020, 0xe28aa001); // ADD r10,r10,#1
    mem_write32(va + 1024, 0xe28aa002);
    mem_write32(va + 1028, 0xeafffffe); // B .
    MMU_CHECK(arm_exec() == 200 && arm.reg[10] == 3 && PC == va + 1028);
    MMU_CHECK(pccache == (va + 1024) >> 10);
    // New opcodes in the same subpage must be immediately visible.
    mem_write32(data + 1028, 0xe28aa004);
    mem_write32(data + 1032, 0xeafffffe);
    MMU_CHECK(arm_exec() == 200 && arm.reg[10] == 7 && PC == va + 1032);
    mem_set_privilege(0);
    MMU_CHECK(pccache == UINT32_MAX);
    mem_set_privilege(1);
    MMU_CHECK(arm_exec() == 200 && pccache == (va + 1024) >> 10);

    // Hot scalar accesses and a full STM/LDM must share the same AP tags.
    // The base is in the register list. SA-110 stores the old base, then
    // writes back. Loading the base register overrides early writeback.
    const uint32_t slot = va + 64;
    rpc_write32(slot, 0x12345678);
    rpc_write8(slot + 1, 0xbe);
    MMU_CHECK(rpc_read32(slot) == 0x1234be78 && rpc_read8(slot + 1) == 0xbe);
    arm.reg[0] = 27; arm.reg[2] = slot; arm.reg[9] = 83;
    MMU_CHECK(rpc_multiple(0xe8a20205, slot, slot + 12));
    MMU_CHECK(arm.reg[2] == slot + 12 && rpc_read32(slot + 4) == slot);
    arm.reg[0] = arm.reg[9] = 0;
    MMU_CHECK(rpc_multiple(0xe8b20205, slot, slot + 12));
    MMU_CHECK(arm.reg[2] == slot && arm.reg[0] == 27 && arm.reg[9] == 83);
    MMU_CHECK(!rpc_multiple(0xe8820003, va + 1020, 0)); // crosses AP boundary
    mem_set_privilege(0);
    MMU_CHECK(!rpc_scalar(slot, 1) && !rpc_scalar(slot, 2));
    mem_set_privilege(1);
    MMU_CHECK(arm_exec() == 200 && pccache == (va + 1024) >> 10);

    // All four virtual aliases have the same low six data index bits.
    // Grant every quarter of the cache, then promote their backing page
    // to an L2 table. The first page walk must revoke every direct store.
    const uint32_t alias[] = { l2, 0x01404000, 0x01804000, 0x01c04000 };
    for (unsigned i = 1; i < 4; ++i)
        mem_write32(RAM + 4*(alias[i] >> 20), RAM | 0xc02);
    rpc_write32(l2 + 512, 0); // invalidates its old tag
    for (unsigned i = 0; i < 4; ++i)
        rpc_write32(alias[i] + 512, 0);
    for (unsigned i = 0; i < 4; ++i)
        MMU_CHECK(rpc_scalar(alias[i], 2) == main_ram + 0x4000/4);
    MMU_CHECK(arm_exec() == 200 && pccache == (va + 1024) >> 10);
    for (unsigned i = 0; i < 4; ++i)
        MMU_CHECK(!rpc_scalar(alias[i], 2));
    arm.reg[0] = 0xff2;
    arm.reg[1] = 0;
    arm_store_multiple(0xe8820003, l2, 0); // STMIA r2,{r0,r1}
    MMU_CHECK(pccache == UINT32_MAX && *getpccache(va) == 42);
    mem_write32(RAM + 4 * (VRAM >> 20), VRAM | 0xc02);
    mem_write32(RAM + 4 * ((VRAM + 2*MIB) >> 20), (VRAM + 2*MIB) | 0xc02);
    mem_write32(l1, VRAM | 1);
    mem_write32(VRAM, 0xff2);
    MMU_CHECK(*getpccache(va) == 42);
    mem_write32(VRAM + 2*MIB, MIB | 0xff2);
    MMU_CHECK(*getpccache(va) == 43);

    MMU_CHECK(!rpc_scalar(VRAM + 2*MIB, 2));
    MMU_CHECK(!rpc_batch.done && steps == before + 1000);
    puts("PASS: live scalar and ARM block transfers, writeback and RAM guards");
    cp15_write(0xee030f10, 0);
    MMU_CHECK(!rpc_entry(va, 0)->tag && physical(va, PEEK) == UINT32_MAX);
    cp15_write(0xee010f10, 0x70);
    puts("PASS: MMU subpages, privilege, descriptor stores, aliases and modified code");
#undef MMU_CHECK
}
