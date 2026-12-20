// SPDX-License-Identifier: GPL-2.0-only
// Last stage of --selftest only. Reuses the synthetic ROM, RAM and VRAM.
static void mmu_selftest(void)
{
#define MMU_CHECK(c) do { if (!(c)) fatal("MMU self-test failed: %s\n", #c); } while (0)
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
    uint32_t privileged = mappings[0][0].tag;
    mem_set_privilege(0);
    MMU_CHECK(*getpccache(va) == 24 && mappings[0][0].tag != privileged);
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

    cp15_write(0xee030f10, 0);
    MMU_CHECK(!mappings[0][0].tag && physical(va, PEEK) == UINT32_MAX);
    cp15_write(0xee010f10, 0x70);
    puts("PASS: MMU subpages, privilege, descriptor stores, aliases and modified code");
#undef MMU_CHECK
}
