// SPDX-License-Identifier: GPL-2.0-only
// Differential fixture. Link with the same flags, arm.o and common.o as
// icebird.c. Works with both HDMI and the uncached word-fetch tracer.
// All instructions and page tables are synthetic. No ROM file or hardware.
#define main firmware_main
#include "icebird.c"
#undef main

enum {
    CODE = 0x3c0, PATCH = 43, TABLE = 0x4000, BANK0 = 0x10000,
    VARIANTS = 16, BATCHES = 32
};
static uint32_t digest = 0x73161bad;

static void mix(uint32_t value)
{
    digest = (digest ^ value) * 16777619u;
}

// Generate valid ARMv4 data processing instructions. Restrict destinations
// to r0-r6, keep the S bit set for test/compare and reserve Rn for MOV/MVN.
// Rotate immediate, immediate shift and register shift all occur.
static uint32_t alu(unsigned op, unsigned cond, uint32_t bits)
{
    unsigned test = op >= 8 && op <= 11;
    unsigned s = test || (bits & 16);
    unsigned rn = (op == 13 || op == 15) ? 0 : (bits >> 5) % 7;
    unsigned rd = test ? 0 : (bits >> 9) % 7;
    uint32_t arg = (bits >> 16) % 7;
    switch ((bits >> 24) % 3) {
        case 0: arg = (1u << 25) | (bits >> 20); break;
        case 1: arg |= (bits >> 12) & 0xfe0; break;
        case 2: arg |= 0x10 | (bits & 0x60) | (((bits >> 20) % 7) << 8); break;
    }
    return (cond << 28) | (op << 21) | (s << 20) |
           (rn << 16) | (rd << 12) | arg;
}

static void trial(unsigned mode, unsigned variant)
{
    // One code page plus another VA for self-modifying stores, two pages
    // of data and two for the stack. Cross a 1 KiB fetch grant on each lap.
    uint32_t va = (mode & 16) ? 0x81000000u : 0x01000000u;
    uint32_t *l2 = main_ram + TABLE/4, *bank = main_ram + BANK0/4;
    uint32_t *data = bank + 2048, *stack = data + 2048;
    uint32_t seed = 0x21486253u ^ variant;
    uint32_t program[] = {
        0xe088c107, // ADD r12,r8,r7,LSL #2
        0xe89c000f, // LDMIA r12,{r0-r3}
        0xe5dc4007, // LDRB r4,[r12,#7]
        0xe0255004, // EOR r5,r5,r4
        // Words 4..23 use all condition codes, including AL and NV.
        [24] = 0xe3100001, // TST r0,#1
        0x0a000000, // BEQ word 27
        0xe5cc1000, // STRB r1,[r12]
        0xe59c4001, // LDR r4,[r12,#1] (unaligned rotation)
        0xe5cc200f, // STRB r2,[r12,#15]
        0xe0800004, // ADD r0,r0,r4
        0xe599a000, // LDR r10,[r9] (opcode via alias)
        0xe22aa001, // EOR r10,r10,#1
        0xe589a000, // STR r10,[r9]
        0xeb000007, // BL word 42
        0xe88c000f, // STMIA r12,{r0-r3}
        0xe5cc1006, // STRB r1,[r12,#6]
        0xe58c6008, // STR r6,[r12,#8]
        0xe7d84007, // LDRB r4,[r8,r7]
        0xe7981107, // LDR r1,[r8,r7,LSL #2]
        0xe287707f, // ADD r7,r7,#127
        0xe007700b, // AND r7,r7,r11
        0xeaffffd5, // B word 0
        0xe92d4078, // STMDB sp!,{r3-r6,lr}
        [PATCH] = 0xe2966002, // ADDS r6,r6,#2 (modified each call)
        0xe0030492, // MUL r3,r2,r4
        0xe03116e3, // EORS r1,r1,r3,ROR #13
        0x70800005, // ADDVC r0,r0,r5
        0x60400005, // SUBVS r0,r0,r5
        0xe0222006, // EOR r2,r2,r6
        0xe8bd8078  // LDMIA sp!,{r3-r6,pc}
    };
    for (unsigned i=4; i<24; ++i) {
        seed = seed * 1664525u + 1013904223u;
        // The 16 variants pair each ALU operation with all 16 predicates.
        program[i] = alu(i & 15,(i+variant) & 15,seed);
    }
    memcpy(bank + CODE/4, program, sizeof program);
    program[PATCH] ^= 0x80; // distinguish substituted backing code
    memcpy(bank + 1024 + CODE/4, program, sizeof program);
    for (unsigned i=0; i<2048; ++i) data[i] = (i+1)*seed;
    memset(stack, 0, 8192);
    main_ram[va>>20] = (RAM+TABLE) | 1;
    l2[0] = l2[5] = (RAM+BANK0) | 0xff2;
    for (unsigned i=1; i<=4; ++i) l2[i] = (RAM+BANK0+(i+1)*4096) | 0xff2;
    l2[6] = (RAM+TABLE) | 0xff2;
    cp15_write(0xee080f17,0);
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    arm.reg[7] = arm.reg[11] = 1023; // first LDM crosses a 4 KiB page
    arm.reg[8] = va+4096;
    arm.reg[9] = va+0x5000+CODE+PATCH*4;
    arm.reg[13] = va + ((variant & 1) ? 0x4008 : 0x3fd0);
    arm.reg[15] = va+CODE+8;
    arm.reg[cpsr] |= (variant << 28) | ((mode & 16) ? 0xc0 : 0x0c000000) | mode;

    for (unsigned batch=0; batch<BATCHES; ++batch) {
        if (batch % 8 == 3) {
            // Remap the current PC and the patch alias via actual descriptor
            // stores. No explicit TLB flush here. A stale grant must fail.
            uint32_t desc = l2[0] ^ 4096;
#ifdef ICEBIRD_HDMI
            rpc_write32(va+0x6000,desc);
            rpc_write32(va+0x6014,desc);
#else
            mem_write32(va+0x6000,desc);
            mem_write32(va+0x6014,desc);
#endif
        }
        unsigned long long before = steps;
        if (arm_exec() != 200 || steps != before+200 || arm.mode != mode ||
            current - (va+CODE) >= sizeof program || PC - (va+CODE) >= sizeof program)
            fatal("SA-110 differential exit mode=%x variant=%u batch=%u pc=%08x\n",
                  mode,variant,batch,PC);
        mix(current); mix(last_op); mix(PC); mix(arm.reg[cpsr]);
        for (unsigned i=0; i<16; ++i) mix(arm.reg[i]);
        for (unsigned i=0; i<1027; ++i) mix(data[i]);
        for (unsigned i=1007; i<1026; ++i) mix(stack[i]);
        mix(bank[CODE/4+PATCH]); mix(bank[1024+CODE/4+PATCH]);
    }
}

int main(void)
{
    image = calloc(1,ROM_WINDOW);
    main_ram = calloc(1,128*MIB);
    video = calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32 = debugger_hook_active = 1;
    arm_reset(CPUModel_SA110);
    cp_count = 32; // Omit repetitive MMU/CP15 diagnostics in this test.
    for (unsigned i=0; i<3; ++i) translations[i] = 6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    const unsigned modes[] = { USER, SUPERVISOR, 0x10|USER, 0x10|SUPERVISOR };
    for (unsigned i=0; i<4; ++i)
        for (unsigned j=0; j<VARIANTS; ++j) trial(modes[i],j);
    // Golden digest from the v0.0.46b HDMI interpreter and word-fetch tracer.
    if (digest != 0x6a683f2du) fatal("SA-110 differential mismatch digest=%08x\n",digest);
    printf("PASS: SA-110 differential 26/32-bit steps=%llu digest=%08x\n",steps,digest);
    free(image); free(main_ram); free(video);
    return 0;
}
