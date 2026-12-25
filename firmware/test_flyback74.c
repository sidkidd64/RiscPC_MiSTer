// SPDX-License-Identifier: GPL-2.0-only
// Replay the v73 narrow 16-bit VIDC20 timing through the real write port.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(x) do { if (!(x)) fatal("Flyback74 failed at %d\n",__LINE__); } while (0)

static void timing_write(uint32_t value)
{
    // Like a completed poll, no timestamp is owed. Each timing change
    // must still prohibit deferring the next poll.
    cadence.io=0;
    video_write(0x03400000,value);
    REQUIRE(cadence.io);
}

static void check_modes(void)
{
    video_ctrl=0x78;
    display.controls=64;
    timing_write(0x83000040);
    timing_write(0x84000180);
    timing_write(0x93000021);
    timing_write(0x94000201);
    const uint32_t regs[]={0x80000188,0x9000020b,0xd0001404,0xe000149c};
    for (unsigned i=0;i<4;i++) {
        REQUIRE(rpc_flyback_hz()==50);
        timing_write(regs[i]);
    }
    REQUIRE(rpc_flyback_hz()==60);
    for (unsigned i=0;i<4;i++) {
        for (unsigned bit=0;bit<16;bit++) {
            timing_write(regs[i]^(1u<<bit));
            REQUIRE(rpc_flyback_hz()==50);
        }
        timing_write(regs[i]);
    }
    video_ctrl=0x58;
    REQUIRE(rpc_flyback_hz()==50);
    video_ctrl=0x78;
    for (unsigned bounds=0;bounds<15;bounds++) {
        display.bounds=bounds;
        REQUIRE(rpc_flyback_hz()==50);
    }
    display.bounds=15;
    for (unsigned legacy=0;legacy<=1;legacy++) {
        rpc_legacy_flyback74=legacy;
        timing_write(0x840002c0);
        REQUIRE(rpc_flyback_hz()==60); // 640x480
        timing_write(0x94000121);
        REQUIRE(rpc_flyback_hz()==50); // 640x256
        timing_write(0x84000360);
        timing_write(0x94000279);
        REQUIRE(rpc_flyback_hz()==60); // 800x600
        timing_write(0x84000180);
        REQUIRE(rpc_flyback_hz()==50); // 320x600
        timing_write(0x94000201);
        REQUIRE(rpc_flyback_hz()==(rpc_legacy_flyback74 ? 50 : 60));
    }
    rpc_legacy_flyback74=0;
}

static void check_edges(unsigned legacy)
{
    rpc_legacy_flyback74=legacy;
    unsigned hz=legacy ? 50 : 60;
    frame_edges=frame_ticks=flyback=rpc_field_phase=cursor.reloads=0;
    cursor.init=RAM+0x1000;
    clocks[0]=(struct countdown){19999,19999,0,0};
    clocks[1]=(struct countdown){65535,65535,0,0};
    bank_a.mask=IOMD_IRQA_FLYBACK;
    bank_a.status=0;
    sync_lines();
    unsigned prev=0;
    for (unsigned edge=1;edge<=60*hz;edge++) {
        unsigned due=((uint64_t)edge*2000000+hz-1)/hz;
        rpc_advance(due-prev-1);
        REQUIRE(frame_edges==edge-1 && !flyback && !(arm.event&1));
        rpc_advance(1);
        REQUIRE(frame_edges==edge && flyback && (arm.event&1));
        REQUIRE(cursor.addr==cursor.init && cursor.reloads==edge);
        rpc_advance(1999);
        REQUIRE(read_iocr()&128);
        rpc_advance(1);
        REQUIRE(!(read_iocr()&128) && (bank_a.status&IOMD_IRQA_FLYBACK));
        bank_a.status=0;
        sync_lines();
        prev=due+2000;
    }
    // One long stall covering another minute ends on a field boundary.
    rpc_advance(120000000-2000);
    REQUIRE(frame_edges==120*hz && cursor.reloads==120*hz);
    REQUIRE(flyback && !rpc_field_phase && !frame_ticks && (arm.event&1));
    REQUIRE(clocks[0].expiries==12000 && clocks[1].expiries==240000000/65536);
}

int main(void)
{
    check_modes();
    check_edges(1);
    check_edges(0);
    timing_write(0xd0001405);
    rpc_advance(20000);
    timing_write(0xd0001404);
    rpc_advance(16666);
    REQUIRE(frame_edges==7200 && !flyback);
    rpc_advance(1);
    REQUIRE(frame_edges==7201 && flyback && rpc_field_phase==2);
    puts("PASS: 320x480/16 guest flyback 6000 vs 7200 edges in 120 s, IRQ latch, cursor, mode guards and phase");
    return 0;
}
