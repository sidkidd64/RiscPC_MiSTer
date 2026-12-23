// SPDX-License-Identifier: GPL-2.0-only
// Put a hot target on its own fetch grant. Vary the starting PC so that
// the target is reached with exactly 0..25 guest instructions remaining.
// Reference and fast runs each execute an entire 200-instruction slice.
#define main firmware_main
#include "icebird.c"
#undef main

enum { CHAIN, DIRECT, FORWARD, MUTABLE, MEMORY, HELD_IRQ, KINDS };
enum { ROM_VA=0x03800000, RAM_VA=0x02100000, ALIAS_VA=0x02200000,
       TAIL_DATA=0x02800000, LENGTH=24, ROUNDS=32 };
static unsigned offset_for(unsigned kind) { return 0x400+kind*0x1000; }

static void make_target(unsigned kind)
{
    uint32_t *p=(kind==MUTABLE ? main_ram+MIB/4 : image)+offset_for(kind)/4;
    for (unsigned i=200;i>1;--i) *(p-i)=0xe28bb001; // ADD r11,r11,#1
    // MOV pc,r10 permits an A32 link. MSR CPSR_c,r9 preserves the bank
    // but forces entry from the C status handler instead.
    p[-1]=kind==DIRECT ? 0xe121f009 : 0xe1a0f00a;
    const uint32_t code[LENGTH]={
        0xe2900001, 0xe0b11002, 0x20833001, 0x30244003, // ADDS, ADCS, ADDCS, EORCC
        0xe025500f, 0xe2966001, 0xe0a77006, 0xe0322067, // EOR pc, ADDS, ADC, EORS RRX
        0xe2811003, 0xe0b33002, 0x12844007, 0xe025500f,
        0xe2900003, 0xe0a11003, 0xe0222001, 0x40866000,
        0xe2977001, 0xe0b33007, 0xe025500f, 0xe0844002,
        0xe0311005, 0xe0a66004, 0xe2877003, 0xe1a0f00a  // MOV pc,r10
    };
    memcpy(p,code,sizeof code);
    if (kind==FORWARD) {
        p[0]=0xe3100001; // TST r0,#1
        p[1]=0x0a000008; // BEQ word 11, skipping several possible cuts
        p[12]=0xe3100002;
        p[13]=0x1a000004; // BNE word 19
    }
    if (kind==MEMORY) {
        p[3]=0xe5982000; p[4]=0xe2822003; p[5]=0xe5882000; // LDR/ADD/STR
        p[7]=0xe8980030; p[8]=0xe0955004; p[9]=0xe5885004; // LDM/ADDS/STR
        p[14]=0xe5982400; p[15]=0xe2822007; p[16]=0xe5882400;
    }
}

static void tails(unsigned mode,unsigned kind)
{
    uint32_t target=(kind==MUTABLE ? RAM_VA : ROM_VA)+offset_for(kind);
    unsigned held=kind==HELD_IRQ;
    struct state { ARMState cpu; uint32_t pc,op,priv,words[3]; };
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_PARTIAL_JIT)
    unsigned first=rpc_batch.partial;
#endif
    for (unsigned round=0;round<ROUNDS;round++) {
        if (kind==MUTABLE && !(round%4)) {
            // Patch the first word or one on either side of a cut through
            // another VA. Keep the same descriptor key and fetch pointer.
            const unsigned pos[]={0,7,17,22};
            unsigned n=pos[(round/4)%4];
            rpc_write32(ALIAS_VA+offset_for(kind)+4*n,0xe2900002+round);
        }
        for (unsigned left=0;left<=LENGTH+1;left++) {
            struct state want={0};
            for (unsigned fast=0;fast<2;fast++) {
                rpc_batch.reference=!fast;
                arm_reset(CPUModel_SA110);
                updatemode(mode);
                for (unsigned i=0;i<8;i++)
                    arm.reg[i]=0x9e3779b9u*(round+i+1) ^ (left<<16);
                arm.reg[8]=TAIL_DATA;
                arm.reg[9]=mode|0xc0;
                arm.reg[10]=target;
                arm.reg[11]=0;
                arm.reg[15]=(target-4*(200-left)+8) | (mode&16 ? 0 : 0x0c000000|mode);
                arm.reg[16]=mode|0xc0;
                arm.reg[cpsr]|=(round&15)<<28;
                bank_a.mask=bank_a.status=held ? 0x20 : 0;
                keyboard.status=K_ENABLE;
                keyboard.ready_ticks=held ? 2 : 0;
                sync_lines();
                uint32_t *data=main_ram+2*MIB/4;
                data[0]=round; data[1]=~left; data[256]=0xf0000000+round;
                if (kind==MEMORY && (round&1)) {
                    // Miss before or after a possible partial retirement.
                    uint32_t va=TAIL_DATA+((round&2) ? 1024 : 0);
                    rpc_entry(va,(round&4) ? 1 : 2)->tag=0;
                }
                unsigned long long prior=steps;
                unsigned native=rpc_batch.translated, entries=irq_entries;
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_PARTIAL_JIT)
                unsigned prior_parts=rpc_batch.partial;
#endif
                if (arm_exec()!=200 || steps-prior!=200 || arm.mode!=mode ||
                    arm.event!=held || irq_entries!=entries || keyboard.ready_ticks ||
                    (held && !(keyboard.status&K_EMPTY)) || arm.reg[11]!=199-left)
                    fatal("Tail boundary mode=%x kind=%u round=%u left=%u\n",mode,kind,round,left);
                if (kind!=FORWARD && (PC!=target+4*(left%LENGTH) ||
                    current!=(left ? target+4*((left-1)%LENGTH) : target-4)))
                    fatal("Tail PC mode=%x kind=%u left=%u pc=%08x last=%08x\n",
                          mode,kind,left,PC,current);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_PARTIAL_JIT)
                // No subsequent scalar fetch can repair the tag when
                // the final partial form consumes the whole budget.
                if (fast && (kind==CHAIN || kind==DIRECT) && (left==4 || left==8) &&
                    rpc_batch.partial!=prior_parts && pccache!=(current>>10))
                    fatal("Short fetch page mode=%x kind=%u left=%u pc=%08x tag=%x\n",
                          mode,kind,left,current,pccache);
#endif
                struct state now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode,
                                  .words={data[0],data[1],data[256]}};
                if (!fast) {
                    if (rpc_batch.translated!=native) fatal("Native reference\n");
                    want=now;
                } else if (memcmp(&now,&want,sizeof now))
                    fatal("Tail mismatch mode=%x kind=%u round=%u left=%u pc=%08x/%08x op=%08x/%08x\n",
                          mode,kind,round,left,current,want.pc,last_op,want.op);
            }
        }
    }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_PARTIAL_JIT)
    if ((kind==CHAIN || kind==DIRECT) && first==rpc_batch.partial)
        fatal("No partial target mode=%x kind=%u\n",mode,kind);
#endif
}

// A 24-instruction loop ends successive 200-step slices after words 8,
// 16 and 24. Neither PC nor the arithmetic flags are reset between them.
// Use the same scalar-verified program and initial state for both builds.
enum { TIMED_PC=ROM_VA+0x20000, WINDOWS=24000, COUNT=200*WINDOWS };
static const uint32_t timed_code[LENGTH]={
    0xe2800001, 0xe0911002, 0xe0a22003, 0x20233000, // ADD, ADDS, ADC, EORCS
    0xe0255001, 0xe0277002, 0xe0833007, 0xe0b22005, // carry across word 8
    0xe0a33001, 0xe5984000, 0xe0244002, 0xe5884000, // ADC, LDR/EOR/STR
    0xe0255004, 0xe0877003, 0xe0222000, 0xe0b11007, // carry across word 16
    0xe0a22004, 0xe5986004, 0xe0b66005, 0xe5886004, // ADC, LDR/ADCS/STR
    0xe0277006, 0xe0a55006, 0xe0211002, 0xe1a0f00a  // MOV pc,r10
};

static void timed_reset(unsigned reference)
{
    rpc_batch.reference=reference;
    arm_reset(CPUModel_SA110);
    updatemode(16|SUPERVISOR);
    for (unsigned r=0;r<8;++r) arm.reg[r]=r*0x9e3779b9u;
    arm.reg[8]=TAIL_DATA;
    arm.reg[10]=TIMED_PC;
    arm.reg[15]=TIMED_PC+8;
    arm.reg[16]=0x200000d3;
    main_ram[2*MIB/4]=0xcafef00d;
    main_ram[2*MIB/4+1]=0x7183d5ab;
}
static uint32_t timed_digest(void)
{
    uint32_t sum=current^last_op^arm.mode^arm.event;
    for (unsigned r=0;r<17;r++) sum=sum*31u+arm.reg[r];
    for (unsigned i=0;i<2;++i) sum=sum*31u+main_ram[2*MIB/4+i];
    return sum;
}
static void benchmark_tails(void)
{
    static uint32_t expected[WINDOWS];
    for (unsigned fast=0;fast<2;fast++) {
        timed_reset(!fast);
        unsigned prior=rpc_batch.translated;
        for (unsigned i=0;i<WINDOWS;i++) {
            unsigned off=8*(1+i%3);
            if (arm_exec()!=200 || PC!=TIMED_PC+4*(off%LENGTH) || arm.event ||
                current!=TIMED_PC+4*(off-1) || last_op!=timed_code[off-1])
                fatal("Tail timing boundary window=%u\n",i);
            if (!fast) expected[i]=timed_digest();
            else if (timed_digest()!=expected[i]) fatal("Tail timing mismatch window=%u\n",i);
        }
        if (!fast && rpc_batch.translated!=prior) fatal("Native timing reference\n");
    }
    puts("PASS: 24000 paired tail windows, 8/16/24 step endings, flags and live data");
    timed_reset(0);
    unsigned native=rpc_batch.translated;
    unsigned long long prior=steps, start=rpc_now();
    for (unsigned i=0;i<WINDOWS;i++) arm_exec();
    unsigned long long elapsed=rpc_now()-start;
    unsigned delta=rpc_batch.translated-native;
    uint32_t sum=timed_digest();
    if (!elapsed || steps-prior!=COUNT || arm.event || PC!=TIMED_PC ||
        arm.reg[0]!=COUNT/LENGTH || sum!=expected[WINDOWS-1] || sum!=0xc2d828b8u)
        fatal("Tail timing run failed pc=%08x laps=%u digest=%08x\n",PC,arm.reg[0],sum);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (delta<COUNT*9u/10) fatal("Insufficient native coverage in tail timing run\n");
#endif
    printf("Synthetic tails MIPS=%.2f native=%.1f%% steps=%u digest=%08x\n",
           2.0*COUNT/elapsed,100.0*delta/COUNT,COUNT,sum);
}

int main(int argc,char **argv)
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
    cp_count=32;
    main_ram[ROM_VA>>20]=0xc02;
    main_ram[RAM_VA>>20]=main_ram[ALIAS_VA>>20]=(RAM+MIB)|0xc02;
    main_ram[TAIL_DATA>>20]=(RAM+2*MIB)|0xc02;
    for (unsigned kind=0;kind<KINDS;++kind) make_target(kind);
    memcpy(image+(TIMED_PC-ROM_VA)/4,timed_code,sizeof timed_code);
    watch_ram=1;
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    if (argc==2 && !strcmp(argv[1],"--bench")) benchmark_tails();
    else {
        const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
        for (unsigned mode=0;mode<4;mode++)
            for (unsigned kind=0;kind<KINDS;kind++) tails(modes[mode],kind);
        printf("PASS: %u paired tail windows, 0..25 remaining, C and chained entries, joins, aliases, grants, held IRQ\n",
               4*KINDS*ROUNDS*(LENGTH+2));
    }
    free(image); free(main_ram); free(video);
    return 0;
}
