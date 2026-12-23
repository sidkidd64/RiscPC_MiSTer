// SPDX-License-Identifier: GPL-2.0-only
// Differential timer polling, independent of any ROM or desktop media.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(x) do { if (!(x)) fatal("Boot timer check failed line %d\n",__LINE__); } while (0)

enum { CODE=0x02100000, ALIAS=0x02200000, IO=0x03200000 };
enum { NORMAL, OPT_OUT, HELD_IRQ, CROSS, WRITEBACK, SHIFT, TIMER1, REMAP, NOT_TAKEN, N_KINDS };
struct state {
    ARMState cpu;
    struct countdown timers[2];
    unsigned pc, op, accesses, privilege, tick_status, line, memory;
};
static unsigned trials, hits;

// Move a latch/read pair through both sides of the first device tick.
// A zero count also tests the IRQ latch and reload at the midpoint.
static void attempt(unsigned mode,unsigned kind,unsigned lead,unsigned variant)
{
    unsigned eq=!(variant&1), seed=lead%11 ? (lead*23u+11)&255u : 0;
    unsigned offset=kind==CROSS ? 0xbf8 : 0x6ec;
    uint32_t address=CODE+offset;
    uint32_t store=(variant&2 ? 0xe5c0104c : 0xe580104c); // STR[B] r1,[r0,#0x4c]
    uint32_t load=(variant&4 ? 0xe5d02040 : 0xe5902040);  // LDR[B] r2,[r0,#0x40]
    uint32_t cmp=(variant&8 ? 0xe1320003 : 0xe1520003);   // TEQ or CMP r2,r3
    if (kind==WRITEBACK) store=0xe5a71000;                // STR r1,[r7,#0]!
    if (kind==SHIFT) cmp|=0x80;                            // shifted operand
    uint32_t ops[]={store,load,cmp,eq ? 0x0afffffb : 0x1afffffb,
                    0xe2844001,0xeafffffe};              // ADD r4,r4,#1; B .
    for (unsigned i=0;i<6;i++) rpc_write32(ALIAS+offset+4*i,ops[i]);
    struct state expected={0};
    for (unsigned fast=0;fast<2;fast++) {
        main_ram[IO>>20]=(kind==REMAP ? RAM+2*MIB : IO)|0xc02;
        cp15_write(0xee080f17,0);
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        main_ram[(2*MIB+0x40)/4]=seed;
        main_ram[(2*MIB+0x4c)/4]=0x12345678;
        arm.reg[0]=IO+(kind==TIMER1 ? 0x10 : 0);
        arm.reg[1]=0x1234aaaa;
        arm.reg[3]=(seed-(!eq ^ (kind==NOT_TAKEN)))&255u;
        arm.reg[7]=IO+0x4c;
        arm.reg[15]=(address-4*lead+8)|(mode&16 ? 0 : 0x0c000000|mode);
        arm.reg[16]=mode|0xc0;
        arm.reg[cpsr]|=(lead&15)<<28;
        rpc_batch.reference=!fast;
        rpc_batch.trace=rpc_batch.boot_poll=0;
        boot_timer.enabled=kind!=OPT_OUT;
        timer_accesses=24;
        clocks[0]=(struct countdown){19999,seed+1,0,0};
        clocks[1]=(struct countdown){19999,seed+1,0,0};
        keyboard.ready_ticks=2;
        keyboard.status=K_ENABLE;
        bank_b.status=bank_b.mask=0;
        bank_a.mask=IOMD_IRQA_TIMER_0;
        bank_a.status=kind==HELD_IRQ ? IOMD_IRQA_TIMER_0 : 0;
        sync_lines();
        unsigned long long before=steps, laps=boot_timer.laps;
        REQUIRE(arm_exec()==200 && steps-before==200 &&
                !keyboard.ready_ticks && (keyboard.status&K_EMPTY));
        struct state now={.cpu=arm,.pc=current,.op=last_op,.accesses=timer_accesses,
            .privilege=memmode,.tick_status=bank_a.status,.line=bank_b.status,
            .memory=main_ram[(2*MIB+0x4c)/4]};
        memcpy(now.timers,clocks,sizeof clocks);
        if (!fast) expected=now;
        else if (memcmp(&now,&expected,sizeof now))
            fatal("Timer mismatch mode=%u case=%u lead=%u variant=%u pc=%08x/%08x accesses=%u/%u\n",
                  mode,kind,lead,variant,now.pc,expected.pc,now.accesses,expected.accesses);
        if ((!fast || kind!=NORMAL) && boot_timer.laps!=laps)
            fatal("Unexpected timer laps mode=%u case=%u lead=%u variant=%u\n",mode,kind,lead,variant);
        if (fast && kind==NORMAL) {
            if (lead<90) REQUIRE(boot_timer.laps>laps);
            hits+=boot_timer.laps>laps;
        }
    }
    ++trials;
}

int main(void)
{
    image=calloc(1,ROM_WINDOW);
    main_ram=calloc(1,128*MIB);
    video=calloc(1,2*MIB);
    REQUIRE(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=1;
    arm_reset(CPUModel_SA110);
    cp_count=32;
    rpc_input_reset();
    rpc_realtime=0;
    rpc_batch.completed=200; // both ticks due
    watch_ram=1;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    main_ram[CODE>>20]=main_ram[ALIAS>>20]=(RAM+MIB)|0xc02;
    for (unsigned i=0;i<0xc00/4;i++) main_ram[MIB/4+i]=0xe1a00000;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    for (unsigned i=0;i<4;i++) {
        for (unsigned v=0;v<16;v++)
            for (unsigned n=0;n<100;n++) attempt(modes[i],NORMAL,n,v);
        for (unsigned k=1;k<N_KINDS;k++)
            for (unsigned v=0;v<16;v++) attempt(modes[i],k,v*5,v);
    }
    printf("PASS: %u boot poll pairs, %u accelerated, 100-step edges, T0 reload, IRQ, edits and remaps\n",trials,hits);
    free(video); free(main_ram); free(image);
    return 0;
}
