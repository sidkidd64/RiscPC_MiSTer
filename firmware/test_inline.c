// SPDX-License-Identifier: GPL-2.0-only
// Generate each immutable guest loop once. Enter the same warm translation
// with different masks, predicates, source registers and privilege levels.
#define main firmware_main
#include "icebird.c"
#undef main
static uint32_t seed=0x5c71f00d;
static uint32_t draw_rand(void)
{
    seed^=seed<<13; seed^=seed>>17; seed^=seed<<5;
    return seed;
}
enum { PROGRAMS=192, TRIALS=32, LENGTH=16 };
static void make_loop(unsigned *code,unsigned kind)
{
    for (unsigned i=0;i<LENGTH;++i) {
        uint32_t pred=(draw_rand()%15)<<28, val=draw_rand();
        if (!(i&3)) {
            // Non-control MSR writes, including reserved mask fields.
            code[i]=pred|(val&1 ? 0x0320f000|(draw_rand()&4095) :
                                  0x0120f000|(draw_rand()%15))|(val&0x004e0000);
        } else if ((i&3)==1) {
            code[i]=pred|0x010f1000|(val&0x400000); // MRS
        } else if (kind==0) {
            // No bank changes, even with a pending masked interrupt.
            code[i]=i&1 ? 0xe2b22000 : 0xe168f002; // ADCS or MSR SPSR_f
        } else if (kind==1) {
            // Rn reads a stripped PC, Rm reads the full PC. R6 supplies
            // the active mode to TEQP. Test immediately following ADC.
            code[i]=i&1 ? 0xe2a33000 : 0xe13ff006;
        } else {
            // TSTP/TEQP/CMPP/CMNP, including bank-changing 26-bit results.
            code[i]=pred|0x0110f000|(val&0x006f0000);
            if (val&1) code[i]|=0x02000000|(draw_rand()&4095);
            else code[i]|=draw_rand()&0xfef;
        }
    }
    if (kind==2) {
        code[2]=0xe13ff06f; // TEQP pc,pc,RRX
        code[3]=0x52a33000; // ADCPL
        code[6]=0xe17ff02f; // CMNP pc,pc,LSR #32
    }
    code[LENGTH]=0xea000000|((-(LENGTH+2))&0xffffff);
}
static unsigned trial(unsigned pc,unsigned mode,unsigned irq,unsigned t)
{
    uint32_t bits=(draw_rand()&0xf00000c0)|mode|(irq<<7), data[15];
    for (unsigned r=0;r<15;r++) data[r]=draw_rand();
    data[6]=(data[6]&~3u)|(mode&3);
    if (pc==1024*(PROGRAMS+1)) {
        data[0]=(t>>1)&1;
        data[1]=0xffffffff;
        data[2]=0x10000006;
    }
    struct sample {
        ARMState cpu;
        uint32_t *aliases[16];
        unsigned addr,op,priv,flags;
    } truth={0};
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned r=0;r<15;r++) arm.reg[r]=data[r];
        arm.reg[15]=(pc+8)|(mode&16 ? 0 : (bits&0xf0000003)|((bits&0xc0)<<20));
        arm.reg[16]=mode&16 ? bits : (data[7]&0xf00000c0)|mode;
        for (unsigned i=0;i<16;++i) arm.spsr[i]=(data[i%15]&0xf00000c0)|mode;
        bank_a.status=bank_a.mask=irq ? 0x20 : 0;
        sync_lines();
        unsigned before=rpc_batch.translated;
        unsigned long long prior=steps;
        if (arm_exec()!=200 || steps-prior!=200 || arm.event!=irq)
            fatal("Status boundary pc=%x mode=%x t=%u\n",pc,mode,t);
        struct sample now={.cpu=arm,.addr=current,.op=last_op,.priv=memmode,.flags=cpsr};
        memcpy(now.aliases,usrregs,sizeof now.aliases);
        if (!fast) {
            if (before!=rpc_batch.translated) fatal("Native reference\n");
            truth=now;
        } else {
            if (memcmp(&truth,&now,sizeof now))
                fatal("Inline pc=%x mode=%x t=%u irq=%u addr=%x/%x op=%x/%x R15=%x/%x R16=%x/%x\n",
                      pc,mode,t,irq,now.addr,truth.addr,now.op,truth.op,arm.reg[15],
                      truth.cpu.reg[15],arm.reg[16],truth.cpu.reg[16]);
            return rpc_batch.translated-before;
        }
    }
    return 0;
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
    rpc_batch.trace=0;
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    const unsigned modes[]={0,1,2,3,16,18,19,31};
    unsigned stable=0,native=0;
    for (unsigned k=0;k<PROGRAMS;++k) {
        unsigned pc=1024*(k+1), kind=k%4;
        make_loop(image+pc/4,kind);
        for (unsigned t=0;t<TRIALS;++t) {
            unsigned count=trial(pc,modes[t%8],!kind && (t&8)!=0,t);
            if (kind<2) stable+=count;
            native+=count;
        }
    }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (stable<PROGRAMS/2*TRIALS*160)
        fatal("Stable status loops lack native coverage: %u\n",stable);
#endif
    // With a held IRQ, TSTP must leave via a guard before writing.
    // RRX keeps I=1 and keeps the SVC bank. The next ADC sees the
    // updated flags in R15. MRS exposes the shifted-in N bit.
    unsigned pc=1024*(PROGRAMS+1);
    const unsigned held[]={0xe3500001,0xe111f062,0xe2a33000,0xe10f4000,0xeafffffa};
    memcpy(image+pc/4,held,sizeof held);
    for (unsigned t=0;t<128;t++) trial(pc,SUPERVISOR,t&1,t);
    puts("PASS: 128 paired SVC26 RRX windows with and without a held IRQ");
    printf("PASS: %u paired inline PSR windows, 8 modes, held IRQ, RRX and live banks, native=%u stable=%u\n",
           PROGRAMS*TRIALS,native,stable);
    free(image); free(main_ram); free(video);
    return 0;
}
