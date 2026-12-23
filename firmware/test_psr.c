// SPDX-License-Identifier: GPL-2.0-only
// Differential MRS CPSR/SPSR tests. Exercise every NZCV/mask combination and
// require native retirement even with an asserted but masked timer IRQ.
#define main firmware_main
#include "icebird.c"
#undef main

enum { CPSR_MATRIX, CPSR_GUARD, SPSR_MATRIX, SPSR_MISMATCH };
static void trial(unsigned mode,unsigned kind,unsigned irq)
{
    const unsigned wide=mode&16, start=kind>=SPSR_MATRIX ? 0xc00 : 0x400*(kind+1);
    unsigned native=0, windows=0;
    for (unsigned bits=0;bits<64;++bits) {
        unsigned psr=((bits&15)<<28)|((bits>>4)<<6)|mode;
        if (irq && !(psr&0x80)) continue;
        struct { uint32_t regs[17],pc,op; } ref={0};
        for (unsigned fast=0;fast<2;++fast) {
            arm_reset(CPUModel_SA110);
            updatemode(mode);
            for (unsigned r=0;r<15;++r) arm.reg[r]=0x1234abcd+r;
            arm.reg[1]=bits&1;
            arm.reg[8]=0x2000;
            arm.reg[15]=(start+8)|(wide ? 0 : (psr&0xf0000003u)|((psr&0xc0)<<20));
            arm.reg[16]=wide ? psr : 0x50000000|mode; // stale 26-bit shadow
            // MRC p15 into R15 can clear the low bits while the active
            // bank stays SVC26. Reuse an already warm translation here.
            if (kind==SPSR_MISMATCH) arm.reg[15]&=~3u;
            for (unsigned bank=0;bank<16;++bank)
                arm.spsr[bank]=0x12340000|(bits<<8)|bank;
            rpc_batch.reference=!fast;
            bank_a.status=bank_a.mask=irq ? 0x20 : 0;
            sync_lines();
            if (kind==CPSR_GUARD) rpc_entry(0x2000,1)->tag=0;
            unsigned before=rpc_batch.translated;
            unsigned long long prior=steps;
            if (arm_exec()!=200 || steps!=prior+200 || arm.mode!=mode || arm.event!=irq)
                fatal("MRS boundary mode=%x kind=%u bits=%u irq=%u\n",mode,kind,bits,irq);
            if (kind>=SPSR_MATRIX && arm.reg[14]!=(ARM_MODE_HAS_SPSR(mode) ?
                arm.spsr[mode&15] : psr))
                fatal("Wrong SPSR bank mode=%x kind=%u bits=%u irq=%u\n",mode,kind,bits,irq);
            if (!fast) {
                if (before!=rpc_batch.translated) fatal("MRS reference used native code\n");
                memcpy(ref.regs,arm.reg,sizeof ref.regs);
                ref.pc=current;
                ref.op=last_op;
            } else {
                if (memcmp(ref.regs,arm.reg,sizeof ref.regs) || ref.pc!=current || ref.op!=last_op)
                    fatal("MRS mismatch mode=%x kind=%u bits=%u irq=%u\n",mode,kind,bits,irq);
                native+=rpc_batch.translated-before;
                ++windows;
            }
        }
    }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if ((kind==CPSR_MATRIX || kind==SPSR_MATRIX) && native<130*windows)
        fatal("MRS native coverage mode=%x kind=%u irq=%u retired=%u\n",mode,kind,irq,native);
#else
    (void)native;
    (void)windows;
#endif
}

int main(void)
{
    image=calloc(1,ROM_WINDOW);
    main_ram=calloc(1,128*MIB);
    video=calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=1;
    arm_reset(CPUModel_SA110);
    rpc_batch.trace=0;
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    // All fifteen predicates, each with a distinct destination and sentinel.
    for (unsigned cc=0;cc<15;++cc) image[0x400/4+cc]=(cc<<28)|0x010f0000|(cc<<12);
    image[0x400/4+15]=0xeaffffef; // B word 0
    for (unsigned cc=0;cc<15;++cc) image[0xc00/4+cc]=(cc<<28)|0x014f0000|(cc<<12);
    image[0xc00/4+15]=0xeaffffef; // B word 0
    // A failed MRS must preserve both its destination and the 26-bit
    // shadow while ADC consumes the carry left by CMP. Evict the following
    // read grant before every sample to check commit before a side exit.
    image[0x800/4+0]=0xe3510000; // CMP r1,#0
    image[0x800/4+1]=0x110f0000; // MRSNE r0,CPSR
    image[0x800/4+2]=0xe0a02003; // ADC r2,r0,r3
    image[0x800/4+3]=0xe5984000; // LDR r4,[r8]
    image[0x800/4+4]=0xeafffffa; // B word 0
    image[0x2000/4]=0xdeadbeef;
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR,16|SYSTEM};
    for (unsigned i=0;i<5;i++)
        for (unsigned kind=CPSR_MATRIX;kind<=SPSR_MATRIX;kind++)
            for (unsigned irq=0;irq<2;irq++) trial(modes[i],kind,irq);
    for (unsigned irq=0;irq<2;irq++) trial(SUPERVISOR,SPSR_MISMATCH,irq);
    puts("PASS: 1536 paired MRS windows, CPSR/SPSR banks, SYS, SVC26 low bits, guards and held IRQ");
    free(image); free(main_ram); free(video);
    return 0;
}
