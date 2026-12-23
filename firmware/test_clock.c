// SPDX-License-Identifier: GPL-2.0-only
// Test monotonic timestamps and compare every timer update with the full
// edge calculation, including handoff, mode changes and long host pauses.
#define main firmware_main
#include "icebird.c"
#undef main

static uint32_t clock_seed=0x5d33a15u;
static uint32_t clock_random(void)
{
    clock_seed^=clock_seed<<13;
    clock_seed^=clock_seed>>17;
    clock_seed^=clock_seed<<5;
    return clock_seed;
}

// Check every placement of zero through twelve slower batches. A cold
// start or one preemption must not decide the path. Pair wins are counted
// before sorting and the 5% threshold is applied before ns rounding.
static void test_clock_choice(void)
{
    struct rpc_clock_trial trial;
    for (unsigned mask=0;mask<4096;++mask) {
        unsigned wins=0;
        for (unsigned i=0;i<12;++i) {
            unsigned fast=(mask>>i)&1;
            wins+=fast;
            trial.ticks[0][i]=600;
            trial.ticks[1][i]=fast ? 510 : UINT32_MAX;
        }
        if (rpc_clock_choose(&trial)!=(wins>=8) || trial.wins!=wins ||
            trial.ns[0]!=1172 || (wins>=7 && trial.ns[1]!=996))
            fatal("Clock vote mask=%u\n",mask);
    }
    for (unsigned extra=0;extra<=1;extra++) {
        for (unsigned i=0;i<12;i++) {
            trial.ticks[0][i]=2000;
            trial.ticks[1][i]=i<6 ? 1900+extra : 1900;
        }
        if (rpc_clock_choose(&trial)!=!extra)
            fatal("Clock threshold extra=%u\n",extra);
    }
    // A low median alone is insufficient. Sorting before comparing
    // would turn these six paired wins into twelve.
    for (unsigned i=0;i<12;i++) {
        trial.ticks[0][i]=i<6 ? 500 : 800;
        trial.ticks[1][i]=i<6 ? 600 : 350;
    }
    if (rpc_clock_choose(&trial) || trial.wins!=6) fatal("Clock pairing\n");
    // A single unusually fast libc batch cannot veto eleven clear wins.
    for (unsigned i=0;i<12;i++) {
        trial.ticks[0][i]=i ? 580 : 320;
        trial.ticks[1][i]=i ? 505 : 510;
    }
    if (!rpc_clock_choose(&trial) || trial.wins!=11)
        fatal("Clock outlier\n");
    puts("PASS: 4096 paired clock votes, median threshold and outlier rejection");
}

static void test_reads(void)
{
    const uint32_t seconds[]={0,1,2147,2148,INT32_MAX,UINT32_MAX};
    const uint32_t nanos[]={0,1,499,500,501,999999499,999999500,999999999};
    for (unsigned i=0;i<sizeof seconds/sizeof *seconds;++i)
        for (unsigned j=0;j<sizeof nanos/sizeof *nanos;++j)
            if (rpc_tick32(seconds[i],nanos[j])!=
                ((uint64_t)seconds[i]*1000000000+nanos[j])/500)
                fatal("Timer conversion %u,%u\n",i,j);

    for (unsigned mode=0;mode<3;++mode) {
        if (mode==0) setenv("RISCPC_CLOCK","libc",1);
        else unsetenv("RISCPC_CLOCK");
        rpc_clock_select();
#ifdef RPC_ARM_MONOTONIC
        if (!mode && rpc_direct_clock) fatal("Forced libc ignored\n");
        // Exercise even a slower direct path on a supporting emulator.
        // On failure the very next read must use the libc fallback.
        if (mode==2) rpc_direct_clock=1;
#endif
        uint64_t before=rpc_libc_tick();
        for (unsigned i=0;i<4096;++i) {
            uint64_t t=rpc_now(), after=rpc_libc_tick();
            if (t<before || t>after) fatal("Monotonic read %u,%u\n",mode,i);
            before=after;
        }
    }
    puts("PASS: 48 clock conversions, 12288 bracketed monotonic samples");
}

struct clock_state {
    struct countdown timers[2];
    unsigned phase,fields,elapsed,pulse,addr,reloads,events,status;
};

static struct clock_state capture_clock(void)
{
    struct clock_state s={{clocks[0],clocks[1]},rpc_field_phase,frame_edges,
                          frame_ticks,flyback,cursor.addr,cursor.reloads,arm.event,bank_a.status};
    return s;
}

static void restore_clock(struct clock_state s)
{
    clocks[0]=s.timers[0]; clocks[1]=s.timers[1];
    rpc_field_phase=s.phase;
    frame_edges=s.fields;
    frame_ticks=s.elapsed;
    flyback=s.pulse;
    cursor.addr=s.addr;
    cursor.reloads=s.reloads;
    arm.event=s.events;
    bank_a.status=s.status;
}

static int countdown_matches(struct countdown a,struct countdown b)
{
    return a.reload==b.reload && a.count==b.count &&
           a.snapshot==b.snapshot && a.expiries==b.expiries;
}

static void check_update(unsigned i,unsigned rate,uint64_t delta)
{
    struct clock_state prior=capture_clock();
    if (delta) {
        if (rpc_field_phase==UINT32_MAX) rpc_field_phase=frame_ticks*5;
        rpc_edges(delta,rate);
    }
    struct clock_state expected=capture_clock();
    restore_clock(prior);
    uint64_t now=rpc_last_tick+delta;
    rpc_sync(now);
    if (rpc_last_tick!=now || !countdown_matches(clocks[0],expected.timers[0]) ||
        !countdown_matches(clocks[1],expected.timers[1]) || rpc_field_phase!=expected.phase ||
        frame_edges!=expected.fields || frame_ticks!=expected.elapsed || flyback!=expected.pulse ||
        cursor.addr!=expected.addr || cursor.reloads!=expected.reloads ||
        arm.event!=expected.events || bank_a.status!=expected.status)
        fatal("Clock mismatch trial=%u rate=%u ticks=%llu\n",i,rate,(unsigned long long)delta);
}

int main(void)
{
    test_clock_choice();
    test_reads();
    rpc_clock_selftest();
    rpc_last_tick=UINT32_MAX-127;
    for (unsigned i=0;i<262144;++i) {
        unsigned vga=(clock_random()&1);
        video_ctrl=(vga || (i&2)) ? 0x20 : 0;
        display.raw[0x94]=display.raw[0x93]+(vga ? 480 : 256);
        bank_a.mask=clock_random();
        bank_a.status=clock_random();
        arm.event=clock_random();
        if (!(i&31)) {
            rpc_field_phase=UINT32_MAX;
            frame_ticks=clock_random()%40000;
            flyback=frame_ticks<2000;
            for (unsigned k=0;k<2;++k) {
                clocks[k].reload=clock_random();
                clocks[k].count=clock_random();
            }
        }
        uint64_t delta=clock_random()%100;
        switch (i&15) {
        case 1: delta=0; break;
        case 2: delta=clocks[0].count; break;
        case 3: delta=1; break;
        case 4: delta=(uint64_t)clocks[1].count+1; break;
        case 5: delta=UINT64_C(0x100000000)+clock_random(); break;
        case 6: delta=2000000; break;
        case 7: delta=(199999-rpc_field_phase)/(vga ? 6 : 5); break;
        case 8: delta=1; break;
        case 9: delta=1999; break;
        case 10: delta=1; break;
        case 11: clocks[1].count=clocks[1].reload=0; delta=65536; break;
        case 12: clocks[1].count=clocks[1].reload=UINT16_MAX; break;
        }
        check_update(i,vga ? 6 : 5,delta);
    }
    puts("PASS: 262144 timer updates, IRQ edges, 50/60 Hz switches, pulse width and host stalls");
    return 0;
}
