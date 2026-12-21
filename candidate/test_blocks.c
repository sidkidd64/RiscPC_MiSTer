// SPDX-License-Identifier: GPL-2.0-only
// Build beside icebird.c with the HDMI arm.o and common.o. No guest ROM,
// I/O devices or clock needed. Execute each generated program twice, first
// with the reference interpreter, then with the normal desktop backend.
#define main firmware_main
#include "icebird.c"
#undef main

enum {
    L2_OFF = 0x4000, CODE_OFF = 0x10000, MEM_WORDS = 5 * 1024,
    PATCH_WORD = 39, CASES = 64, BATCHES = 192, ROM_CASE = CASES
};

// Full snapshots catch overwritten RAM, stale immediates and side effects
// that cancel out by the final lap. Include both physical instruction pages.
static struct snapshot {
    uint32_t regs[17], pc, op, memory[MEM_WORDS];
} expected[BATCHES];

static uint32_t block_alu(unsigned i, unsigned variant, uint32_t r)
{
    // Use all sixteen ALU operations. The first 16 cases cycle each through
    // every predicate. Remaining cases exercise longer runs of AL opcodes.
    unsigned op = i & 15, cond = variant < 16 ? ((variant + i) & 15) : 14;
    unsigned test = op >= 8 && op < 12;
    unsigned set = test || (r & 16);
    unsigned rn = (op == 13 || op == 15) ? 0 : (r >> 4) % 7;
    unsigned rd = test ? 0 : (r >> 12) % 7;
    uint32_t rhs = (r >> 20) % 7;
    // Keep an extra set of programs entirely within the A32 ALU subset.
    // These run hot long enough for direct execution, including ADC/SBC
    // and rotated logical immediates with both carry outcomes.
    if (variant >= 32) {
        if (variant >= 48) cond = (i + variant) % 15;
        if (r & 4) rhs = (1u << 25) | (r >> 20);
    } else switch ((r >> 2) & 3) {
        case 0: rhs = (1u << 25) | (r >> 20); break; // rotated immediate
        case 1: rhs |= (r >> 8) & 0xfe0; break;      // immediate shift
        case 2: rhs |= 0x10 | (r & 0x60) | (((r >> 22) % 7) << 8); break;
    }
    return (cond << 28) | (op << 21) | (set << 20) |
           (rn << 16) | (rd << 12) | rhs;
}

// This immutable loop is long enough to trigger the hot-block threshold.
// Its prime length rotates comparisons through every instruction position.
// Both flag consumers and the relative branch must survive a hot cache hit.
static const uint32_t block_rom[] = {
    0xe02162e2, // EOR r6,r1,r2,ROR #5
    0xe0563084, // SUBS r3,r6,r4,LSL #1
    0xe0a24000, // ADC r4,r2,r0
    0x20811004, // ADDCS r1,r1,r4
    0x30411004, // SUBCC r1,r1,r4
    0xe2911c03, // ADDS r1,r1,#768
    0xe1a001a0, // MOV r0,r0,LSR #3
    0xe0603385, // RSB r3,r0,r5,LSL #7
    0xe0330006, // TEQ r3,r6
    0x11a05003, // MOVNE r5,r3
    0xe3c338ff, // BIC r3,r3,#0xff0000
    0xe1844066, // ORR r4,r4,r6,RRX
    0xe0255083, // EOR r5,r5,r3,LSL #1
    0xe1b000e1, // MOVS r0,r1,ROR #1
    0xe0832004, // ADD r2,r3,r4
    0xe0221000, // EOR r1,r2,r0
    0xeaffffee  // B word 0
};

static void block_trial(unsigned mode, unsigned variant, unsigned reference)
{
    // Reuse VAs across trials. Fetches may cross a 1 KiB AP boundary.
    const unsigned offsets[] = {0x80, 0x3fc, 0x3a0, 0x360};
    uint32_t va = (mode & 16) ? 0x81000000u : 0x01000000u;
    unsigned off = offsets[(variant >> 2) & 3];
    uint32_t *l2 = main_ram + L2_OFF/4, *ram = main_ram + CODE_OFF/4;
    uint32_t seed = 0x216d3201u ^ (variant * 0x9e3779b9u);
    uint32_t code[] = {
        0xe088c107, // ADD r12,r8,r7,LSL #2
        0xe89c000f, // LDMIA r12,{r0-r3} through 4 KiB boundary on first lap
        0xe4dc1004, // LDRB r1,[r12],#4
        0xe51c0001, // LDR r0,[r12,#-1] (unaligned word rotation)
        0xe5ac6004, // STR r6,[r12,#4]!
        0xe44c0001, // STRB r0,[r12],#-1
        0xe7d85087, // LDRB r5,[r8,r7,LSL #1]
        0xe7c80007, // STRB r0,[r8,r7]
        // 8..31 are generated. They can write only r0..r6 and flags.
        [32] = 0xe1510124, // CMP r1,r4,LSR #2
        0x2a000000, // BCS word 35
        0xe0400001, // SUB r0,r0,r1
        0xeb000009, // BL word 46
        0xe599a000, // LDR r10,[r9] via code alias
        0xe22aa001, // EOR r10,r10,#1
        0xe589a000, // STR r10,[r9] to the immediately following opcode
        [PATCH_WORD] = 0xe2966002, // ADDS r6,r6,#2 or #3
        0xe58c6004, // STR r6,[r12,#4]
        0xe88c001e, // STMIA r12,{r1-r4}
        0xe287702f, // ADD r7,r7,#47
        0xe007700b, // AND r7,r7,r11
        0xeaffffd2, // B word 0
        0xeafffffe, // Unreachable
        0xe92d4078, // STMDB sp!,{r3-r6,lr}
        0xe0030492, // MUL r3,r2,r4
        0xe0b00003, // ADCS r0,r0,r3
        0xe0d22001, // SBCS r2,r2,r1
        0xe021100f, // EOR r1,r1,pc (includes flags in 26-bit mode)
        0xe8bd8078  // LDMIA sp!,{r3-r6,pc}
    };
    for (unsigned i = 8; i < 32; ++i) {
        seed = seed * 1664525u + 1013904223u;
        code[i] = block_alu(i, variant, seed);
    }
    switch (variant & 3) {
        case 0: code[38] = 0xe02aa001; break; // no patch, keep code hot
        case 1: code[38] = 0xe5c9a000; break; // STRB r10,[r9]
        case 2: code[38] = 0xe8890400; break; // STMIA r9,{r10}
    }

    memset(ram, 0, MEM_WORDS * sizeof *ram);
    memcpy(ram + off/4, code, sizeof code);
    code[PATCH_WORD] ^= 0x80;
    memcpy(ram + 1024 + off/4, code, sizeof code);
    for (unsigned i = 2048; i < 4096; ++i) ram[i] = seed * (i + 1);
    main_ram[va >> 20] = (RAM + L2_OFF) | 1;
    l2[0] = l2[1] = (RAM + CODE_OFF) | 0xff2;  // code and writable alias
    for (unsigned i = 2; i < 5; ++i)
        l2[i] = (RAM + CODE_OFF + 4096*i) | 0xff2;  // data and stack
    l2[5] = (RAM + L2_OFF) | 0xff2;                // page table
    cp15_write(0xee080f17,0);
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    arm.reg[6] = seed;
    arm.reg[7] = arm.reg[11] = 1023;
    arm.reg[8] = va + 0x2000;
    arm.reg[9] = va + 0x1000 + off + PATCH_WORD*4;
    arm.reg[13] = va + ((variant & 4) ? 0x4408 : 0x4fe0);
    arm.reg[15] = va + off + 8;
    arm.reg[cpsr] |= (variant << 28) | ((mode & 16) ? 0xc0 : 0x0c000000) | mode;
    uint32_t first = va + off;
    unsigned span = sizeof code;
    if (variant == ROM_CASE) {
        first = (mode & 16) ? 0x83800000u : 0x03800000u;
        span = sizeof block_rom;
        // Enter the exact same VA in user and privileged 26/32-bit modes.
        arm.reg[15] = (arm.reg[15] & ~arm.r15_mask) | (first + 8);
        for (unsigned i = 0; i < 6; ++i) arm.reg[i] = (i+1) * seed;
    }
    rpc_batch.reference = reference;
    unsigned fast = rpc_batch.accelerated;
    unsigned ticks = clocks[0].count = 65535;
    for (unsigned j = 0; j < BATCHES; ++j) {
        if (variant != ROM_CASE && (j == 32 || j == 64)) {
            // Change the code's physical backing and its alias, without
            // changing the virtual PC or doing an explicit CP15 flush.
            uint32_t desc = l2[0] ^ 4096;
            rpc_write32(va + 0x5000, desc);
            rpc_write32(va + 0x5004, desc);
        }
        if (variant != ROM_CASE && (j == 24 || j == 72)) {
            // Also change a hot loop instruction through a host-side write.
            rpc_write8(va + 0x1000 + off + 42*4, j + 1);
        }
        unsigned long long before = steps;
        ticks -= before ? 2 : 1;
        if (arm_exec() != 200 || steps != before+200 || arm.mode != mode ||
            arm.event || clocks[0].count != ticks ||
            PC - first >= span || current - first >= span)
            fatal("Block boundary mismatch mode=%x case=%u batch=%u pc=%08x\n",
                  mode,variant,j,PC);
        struct snapshot *want = &expected[j];
        if (reference) {
            want->pc = current;
            want->op = last_op;
            memcpy(want->regs, arm.reg, sizeof want->regs);
            memcpy(want->memory, ram, sizeof want->memory);
        } else {
            if (want->pc != current || want->op != last_op)
                fatal("Block fetch mode=%x case=%u batch=%u expected=%08x/%08x got=%08x/%08x\n",
                      mode,variant,j,want->pc,want->op,current,last_op);
            for (unsigned k = 0; k < 17; ++k)
                if (want->regs[k] != arm.reg[k])
                    fatal("Block mode=%x case=%u batch=%u r%u expected=%08x got=%08x\n",
                          mode,variant,j,k,want->regs[k],arm.reg[k]);
            if (memcmp(want->memory, ram, sizeof want->memory))
                for (unsigned k = 0; k < MEM_WORDS; ++k)
                    if (want->memory[k] != ram[k])
                        fatal("Block mode=%x case=%u batch=%u pa=%08x expected=%08x got=%08x\n",
                              mode,variant,j,RAM+CODE_OFF+k*4,want->memory[k],ram[k]);
        }
    }
    if ((rpc_batch.accelerated == fast) != reference)
        fatal("Unexpected grouped instruction count mode=%x case=%u\n",mode,variant);
}

int main(void)
{
    image = calloc(1,ROM_WINDOW);
    main_ram = calloc(1,128*MIB);
    video = calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memcpy(image, block_rom, sizeof block_rom);
    main_ram[0x038] = main_ram[0x838] = 0xc02; // immutable ROM section, AP3
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32 = debugger_hook_active = 1;
    arm_reset(CPUModel_SA110);
    rpc_batch.trace = 0;
    cp_count = 32;
    for (unsigned i = 0; i < 3; ++i) translations[i] = 6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    const unsigned modes[] = {USER, SUPERVISOR, 0x10|USER, 0x10|SUPERVISOR};
    for (unsigned i = 0; i < 4; ++i) {
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        unsigned before_native = rpc_batch.translated;
#endif
        for (unsigned v = 0; v <= CASES; ++v) {
            block_trial(modes[i],v,1);
            block_trial(modes[i],v,0);
        }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        if (rpc_batch.translated == before_native)
            fatal("No native instructions checked in mode %x\n",modes[i]);
#endif
    }
    printf("Native instructions checked: %u\n",rpc_batch.translated);
    printf("PASS: %u paired batches, 26/32-bit ALU, post-index, SMC and MMU aliases\n",
           4 * (CASES + 1) * BATCHES);
    free(image); free(main_ram); free(video);
    return 0;
}
