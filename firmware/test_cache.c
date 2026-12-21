// SPDX-License-Identifier: GPL-2.0-only
// Differential stress for the desktop's 26-bit PC/PSR and hot-block cache.
// Compile in the live target like test_blocks.c. No external files required.
#define main firmware_main
#include "icebird.c"
#undef main

enum {
    BASE = 0x01000000, ALIAS = BASE + MIB, STRIDE = 0x4008,
    SITES = 16, RUN = 128, TOTAL = (SITES + 4) * RUN, PATCH = 27
};
static struct cache_state {
    uint32_t regs[17], pc, op, store, code[SITES];
} oracle[TOTAL];

static uint32_t site(unsigned i)
{
    // All sixteen entry PCs have the same low twelve hash bits.
    return BASE + 0x100 + i * STRIDE;
}

static void trial(unsigned mode, unsigned reference)
{
    uint32_t *ram = main_ram + MIB/4;
    uint32_t random = 0xae913040u;
    const unsigned shift[] = {0, 1, 31, 32, 33, 255, 64, 128};
    memset(ram,0,MIB);
    for (unsigned i=0; i<SITES; ++i) {
        uint32_t *p = ram + (site(i)-BASE)/4;
        random = random * 1664525u + 1013904223u;
        uint32_t loop[] = {
            0xe51f200c, // LDR r2,[pc,#-12] (p[-1])
            0xe28f4074, // ADD r4,pc,#116 (p[32])
            0xe5df8074, // LDRB r8,[pc,#116] (p[33])
            0xe2063007, // AND r3,r6,#7
            0xe79450a3, // LDR r5,[r4,r3,LSR #1] (unaligned)
            0xe0100592, // MULS r0,r2,r5
            0xe0277290, // MLA r7,r0,r2,r7
            0xe0b11062, // ADCS r1,r1,r2,RRX
            0xe0311060, // EORS r1,r1,r0,RRX
            0xe0d10002, // SBCS r0,r1,r2
            0xe1b0c817 | ((i&3)<<5), // MOVS r12,r7,<shift> r8
            0xe0b7700c, // ADCS r7,r7,r12
            0xe3160001, // TST r6,#1
            0x1a000000, // BNE word 15
            0xe0255003, // EOR r5,r5,r3
            0xe206a004, // AND r10,r6,#4
            0xe08ff00a, // ADD pc,pc,r10 (word 18 or 19)
            0xeafffffe, // unreachable
            0xe0877065, // ADD r7,r7,r5,RRX
            0xe1b05877, // MOVS r5,r7,ROR r8
            0xe1570005, // CMP r7,r5
            0xe0b11000 | (random & 0xfe0), // ADCS r1,r1,r0,<shift> #n
            0xe59f902c, // LDR r9,[pc,#44] (p[35])
            0xe316003f, // TST r6,#63
            0x0599b000, // LDREQ r11,[r9]
            0x022bb001, // EOREQ r11,r11,#1
            0x0589b000, // STREQ r11,[r9] via alias of next instruction
            0xe2911000 | (random >> 24), // ADDS r1,r1,#n
            0xe58d1000, // STR r1,[sp]
            0xe2866001, // ADD r6,r6,#1
            0xe59ff008, // LDR pc,[pc,#8] (p[34])
            0xeafffffe,
            random,shift[i%8],site(i),site(i)+ALIAS-BASE+4*PATCH
        };
        p[-1] = random ^ 0xab330091;
        memcpy(p,loop,sizeof loop);
    }
    cp15_write(0xee080f17,0);
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    for (unsigned i=0; i<15; ++i) arm.reg[i] = random*(i+1);
    arm.reg[6] = 0;
    arm.reg[13] = BASE + MIB/2;
    arm.reg[15] = site(0)+8;
    arm.reg[cpsr] |= 0xa0000000 | (mode & 16 ? 0xc0 : 0x0c000000) | mode;
    rpc_batch.reference = reference;
    unsigned native = rpc_batch.translated;
    for (unsigned j=0; j<TOTAL; ++j) {
        // Warm each site, evict its colliding neighbours, then walk all
        // sites in one guest loop by changing only the branch literals.
        if (j % RUN == 0 && j/RUN < SITES)
            arm.reg[15] = (arm.reg[15] & ~arm.r15_mask) | (site(j/RUN)+8);
        if (j == SITES*RUN)
            for (unsigned i=0; i<SITES; ++i)
                rpc_write32(site(i)+ALIAS-BASE+34*4,site((i+1)%SITES));
        // Rotate a live literal without touching the instruction stream.
        // Shift counts hit zero, word-size edges and full low-byte counts.
        if (j<SITES*RUN && !(j%16))
            rpc_write8(site(j/RUN)+ALIAS-BASE+33*4,shift[(j/16)%8]);
        unsigned long long before = steps;
        if (arm_exec()!=200 || steps!=before+200 || arm.mode!=mode || arm.event)
            fatal("Cache boundary mode=%x batch=%u\n",mode,j);
        struct cache_state now = { .pc=current, .op=last_op, .store=ram[MIB/8] };
        memcpy(now.regs,arm.reg,sizeof now.regs);
        for (unsigned i=0; i<SITES; ++i) now.code[i] = ram[(site(i)-BASE)/4+PATCH];
        if (reference) oracle[j] = now;
        else if (memcmp(&now,oracle+j,sizeof now)) {
            const struct cache_state *want=oracle+j;
            for (unsigned k=0; k<17; ++k)
                if (now.regs[k]!=want->regs[k])
                    fatal("Cache mode=%x batch=%u pc=%08x r%u expected=%08x got=%08x\n",
                          mode,j,current,k,want->regs[k],now.regs[k]);
            for (unsigned k=0; k<SITES; ++k)
                if (now.code[k]!=want->code[k])
                    fatal("Cache mode=%x batch=%u site=%u expected=%08x got=%08x\n",
                          mode,j,k,want->code[k],now.code[k]);
            fatal("Cache mode=%x batch=%u PC/op/store expected=%08x/%08x/%08x got=%08x/%08x/%08x\n",
                  mode,j,want->pc,want->op,want->store,now.pc,now.op,now.store);
        }
    }
    if (arm.reg[6]<TOTAL*6) fatal("Guest loop failed to advance\n");
    if (reference && rpc_batch.translated!=native) fatal("Scalar reference translated\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!reference && rpc_batch.translated==native) fatal("No native cache hits\n");
#endif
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
    rpc_batch.trace = 0;
    cp_count = 32;
    main_ram[BASE>>20] = main_ram[ALIAS>>20] = (RAM+MIB)|0xc02;
    for (unsigned i=0; i<3; ++i) translations[i] = 6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    const unsigned modes[] = {USER, 0x10|USER, SUPERVISOR, 0x10|SUPERVISOR};
    for (unsigned i=0; i<4; ++i) {
        trial(modes[i],1);
        trial(modes[i],0);
    }
    printf("PASS: %u paired cache batches, PC literals, shifts, branches, aliases and collisions, native=%u\n",
           4*TOTAL,rpc_batch.translated);
    free(image); free(main_ram); free(video);
    return 0;
}
