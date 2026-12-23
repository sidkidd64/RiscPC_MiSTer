// SPDX-License-Identifier: GPL-2.0-only
// Synthetic SA-110 interpreter throughput only. No ROM file, devices or disks.
enum {
    ROM_PC = 0x03800000, RAM_PC = 0x01000000, DATA_VA = RAM_PC+0x10000,
    STACK_TOP = RAM_PC+0x30000, WORDS = 4096,
    WARMUP = 1000000, TIMED = 20000000, RUNS = 3
};

// One 25-step iteration visits a 16-byte record, calls from ROM to RAM
// and returns via the stack. Both predicates count as fetched instructions,
// exactly like the desktop's Live steps. No branch targets itself.
static const uint32_t rom_loop[] = {
    0xe0893200, // ADD   r3,r9,r0,LSL #4
    0xe89300f0, // LDMIA r3,{r4-r7}
    0xe5d38005, // LDRB  r8,[r3,#5]
    0xe02442e1, // EOR   r4,r4,r1,ROR #5
    0xe0855008, // ADD   r5,r5,r8
    0xe3140001, // TST   r4,#1
    0x10866005, // ADDNE r6,r6,r5
    0x00466005, // SUBEQ r6,r6,r5
    0xe1a0e00f, // MOV   lr,pc
    0xe1a0f00a, // MOV   pc,r10
    0xe88300f0, // STMIA r3,{r4-r7}
    0xe5c31005, // STRB  r1,[r3,#5]
    0xe0822004, // ADD   r2,r2,r4
    0xe5938004, // LDR   r8,[r3,#4]
    0xe0222008, // EOR   r2,r2,r8
    0xe2800001, // ADD   r0,r0,#1
    0xe000000c, // AND   r0,r0,r12
    0xeaffffed  // B     rom_loop
};
static const uint32_t ram_call[] = {
    0xe92d4030, // STMFD sp!,{r4,r5,lr}
    0xe593400c, // LDR   r4,[r3,#12]
    0xe0265108, // EOR   r5,r6,r8,LSL #2
    0xe0070b95, // MUL   r7,r5,r11
    0xe0877004, // ADD   r7,r7,r4
    0xe02116e7, // EOR   r1,r1,r7,ROR #13
    0xe8bd8030  // LDMFD sp!,{r4,r5,pc}
};

static void run_mixed_loop(unsigned count)
{
    unsigned long long before = steps;
    for (unsigned i = 0; i < count; i += 200)
        if (arm_exec() != 200) fatal("Short SA-110 batch\n");
    if (steps-before != count || PC != ROM_PC || arm.reg[13] != STACK_TOP)
        fatal("Unexpected batch count, PC or SP\n");
}

static const char *rpc_engine(void)
{
    if (rpc_batch.reference) return "reference";
    if (rpc_batch.old_burst) return "burst v0.0.47";
#if defined(__arm__) && !defined(RPC_DISABLE_NATIVE)
    if (!rpc_batch.no_native) return "native A32 + decoded";
#endif
    return "decoded";
}

static int rpc_benchmark(void)
{
    image = calloc(1,ROM_WINDOW);
    main_ram = calloc(1,128*MIB);
    video = calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    printf("RiscPC v0.0.65 / synthetic CPU+MMU / %s / no ROM, disk, video or audio\n",
           rpc_engine());
    arm_init();
    rpc_input_reset();
    rpc_batch.trace = 0;
    cp_count = 32;
    prog32 = rpc_realtime = rpc_pcm_live = debugger_hook_active = 1;
    arm_reset(CPUModel_SA110);
    mem_set_privilege(1);
    // One ROM section and 4 KiB RAM pages with 1 KiB permissions.
    main_ram[ROM_PC>>20] = 0x802;
    main_ram[RAM_PC>>20] = (RAM+0x4000) | 1;
    for (unsigned i=0; i<48; ++i)
        main_ram[0x4000/4+i] = (RAM+MIB+i*4096) | 0xff2;
    memcpy(image,rom_loop,sizeof rom_loop);
    rpc_rom_base=image; rpc_rom_bytes=ROM_WINDOW; watch_ram=1;
    memcpy(main_ram+MIB/4,ram_call,sizeof ram_call);
    for (unsigned i=0; i<3; ++i) translations[i] = 6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    uint32_t *data = main_ram+(MIB+DATA_VA-RAM_PC)/4;
    unsigned long long total = 0;
    for (unsigned run=1; run<=RUNS; ++run) {
        for (unsigned i=0; i<WORDS; ++i) data[i] = (i+1)*0x1020305u;
        arm.reg[0] = arm.reg[2] = 0;
        arm.reg[1] = 0x12345678;
        arm.reg[9] = DATA_VA;
        arm.reg[10] = RAM_PC;
        arm.reg[11] = 33;
        arm.reg[12] = WORDS/4-1;
        arm.reg[13] = STACK_TOP;
        arm.reg[15] = (arm.reg[15] & ~arm.r15_mask) | (ROM_PC+8);
        run_mixed_loop(WARMUP);
        unsigned prior = rpc_batch.accelerated, native = rpc_batch.translated;
        unsigned long long start = rpc_now();
        run_mixed_loop(TIMED);
        unsigned long long elapsed = rpc_now()-start; // 2 MHz monotonic ticks
        uint32_t sum = 0;
        for (unsigned i=0; i<WORDS; ++i) sum = sum*31 + data[i];
        // Scalar reference after 840000 iterations, including warm-up.
        if (!elapsed || arm.reg[0] != 0x140 || arm.reg[1] != 0xb4c3dc39 ||
            arm.reg[2] != 0x2cc70dcf || sum != 0x02ffba6c)
            fatal("Speed check failed: r0=%08x r1=%08x r2=%08x RAM=%08x\n",
                  arm.reg[0],arm.reg[1],arm.reg[2],sum);
        total += elapsed;
        unsigned fast = rpc_batch.accelerated - prior;
        if (fast > TIMED || (rpc_batch.reference ? fast != 0 : fast < TIMED/2))
            fatal("Unexpected fast instruction count %u\n", fast);
        printf("CPU run=%u steps=%u seconds=%.4f MIPS=%.3f checksum=%08x burst=%.1f%% native=%.1f%% blocks=%u\n",
               run,TIMED,elapsed/2000000.0,2.0*TIMED/elapsed,sum,100.0*fast/TIMED,
               100.0*(rpc_batch.translated-native)/TIMED,rpc_batch.blocks);
        fflush(stdout);
    }
    printf("PASS: synthetic SA-110 MMU mixed steps=%u MIPS=%.3f\n",
           RUNS*TIMED,2.0*RUNS*TIMED/total);
    free(image); free(main_ram); free(video);
    return 0;
}
