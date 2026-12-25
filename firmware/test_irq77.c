// SPDX-License-Identifier: GPL-2.0-only
// Deterministic host timestamps. Exercise a real frame publication, PCM
// service and the next arm_exec on both sides of the v76/v77 switch.
#define _FILE_OFFSET_BITS 64
#include <time.h>
static unsigned long long start77, finish77;
static unsigned reads77;
static int clock77(clockid_t id,struct timespec *t)
{
    unsigned long long tick=reads77++ ? finish77 : start77;
    t->tv_sec=tick/2000000;
    t->tv_nsec=(tick%2000000)*500;
    return id!=CLOCK_MONOTONIC;
}
#define clock_gettime clock77
#define main firmware_main
#include "icebird.c"
#undef main
#undef clock_gettime
#undef NDEBUG
#include <assert.h>

static void options(void)
{
    unsetenv("RISCPC_BASE77");
    unsetenv("RISCPC_IRQ77");
    assert(rpc_irq77_enabled());
    setenv("RISCPC_IRQ77","0",1);
    assert(!rpc_irq77_enabled());
    setenv("RISCPC_IRQ77","1",1);
    setenv("RISCPC_BASE77","1",1);
    assert(!rpc_irq77_enabled());
    unsetenv("RISCPC_BASE77");
    unsetenv("RISCPC_IRQ77");
    rpc_profile=&rpc_profiles[1];
    assert(!rpc_irq77_enabled());
    rpc_profile=&rpc_profiles[0];
    rpc_batch.reference=1;
    assert(!rpc_irq77_enabled());
    rpc_batch.reference=0;
}

static void publication(unsigned raw,unsigned enabled)
{
    static uint32_t status[1024]={0,IB_ID}, ring[PCM_FRAMES], slot[2][VIDC16_WORDS];
    static struct rpc_audio pcm;
    struct hdmi_port p={.status=status,.vga={slot[0],slot[1]},.vidc16=raw,
                        .audio=&pcm,.rgb_cap=1,.svga=1};
    arm_reset(CPUModel_SA110);
    updatemode(0x10);
    arm.reg[15]=0x408;
    arm.reg[16]=0x10;
    arm.reg[0]=0;
    image[256]=0xe2800001; // ADD r0,r0,#1
    image[257]=0xeafffffd; // B 0x400
    image[6]=0xeafffffe;   // stay in the IRQ handler
    unsigned entries=irq_entries;
    setenv("RISCPC_BASE77",enabled ? "0" : "1",1);
    p.irq77_enabled=rpc_irq77_enabled();
    assert(p.irq77_enabled==enabled);
    start77=rpc_last_tick=(1ull<<32)-250;
    finish77=start77+4000; // 2 ms, crossing the 32-bit tick boundary
    reads77=0;
    status[0]=1u<<24;
    status[IB_HEADER]=VIDC16_MODE|IB_MASK;
    video_ctrl=0x78;
    video_addr[2]=video_addr[3]=VRAM;
    video_addr[1]=VRAM+320*480*2-vidc_transfer(VRAM);
    display.bounds=15;
    display.raw[0x84]=320;
    display.raw[0x94]=480;
    display.raw[0xe0]=0xe000149c;
    display.raw[0x80]=0x80000188;
    display.raw[0x90]=0x9000020b;
    display.raw[0xd0]=0xd0001404;
    ++display.writes;
    assert(rpc_flyback_hz()==60);
    sd0.initialized=1;
    sd0.control=0x20;
    sd0.hz=41666;
    rpc_audio_start(&pcm,ring,status,start77);
    clocks[0]=(struct countdown){19999,3999,0,0};
    clocks[1]=(struct countdown){999,999,0,0};
    bank_a=(struct irq_bank){0,IOMD_IRQA_TIMER_0};
    sync_lines();
    assert(!arm.event);
    rpc_field_phase=176000;
    frame_edges=flyback=cursor.reloads=0;
    frame_ticks=29333;
    hdmi_update(&p,start77/2000);
    assert(p.sent && p.transport==(raw ? VIDC16_MODE : VGA_MODE) && p.scale_ticks==4000);
    assert(p.render_polls==1 && !p.render_active && pcm.tick==finish77);
    assert(pcm.written==96 && !pcm.gaps && !pcm.dropped);
    assert(rpc_last_tick==(enabled ? finish77 : start77));
    assert(arm.event==enabled && p.irq77.sync==enabled && p.irq77.raised==enabled);
    assert(p.irq77.timer0==enabled && p.irq77.timer1==4*enabled);
    assert(p.irq77.flyback==enabled && p.irq77.max_gap==4000*enabled);
    // The IRQ must reach the normal instruction boundary. No direct
    // exception entry in host rendering and no extra guest instructions.
    assert(irq_entries==entries && (arm.mode&15)==0);
    assert(arm_exec()==200 && irq_entries==entries+enabled);
    assert(enabled ? arm.reg[0]<=1 : arm.reg[0]==100);
    rpc_sync(finish77);
    assert(clocks[0].expiries==1 && clocks[1].expiries==4);
    assert(frame_edges==1 && cursor.reloads==1 && flyback && rpc_field_phase==0);
    assert(arm.event==1);
    rpc_audio_tick(&pcm,finish77);
    assert(pcm.written==96 && !pcm.gaps && !pcm.dropped);
    rpc_irq77_report(&p);
    assert(!p.irq77.sync && !p.irq77.max_gap && p.irq77_enabled==enabled);
}

static void stress(unsigned legacy)
{
    struct hdmi_port p={.irq77_enabled=1};
    rpc_legacy_flyback74=legacy;
    unsigned rate=legacy ? 5 : 6;
    unsigned long long origin=rpc_last_tick, ticks=0;
    rpc_realtime=0;
    rpc_irq77_settle(&p,origin+1);
    rpc_realtime=1;
    hdmi_stop=1;
    rpc_irq77_settle(&p,origin+1);
    hdmi_stop=0;
    p.detached=1;
    rpc_irq77_settle(&p,origin+1);
    p.detached=0;
    rpc_irq77_settle(&p,origin-1);
    assert(!p.irq77.sync && rpc_last_tick==origin);

    clocks[0]=(struct countdown){19999,19999,0,0};
    clocks[1]=(struct countdown){65535,65535,0,0};
    frame_edges=frame_ticks=flyback=cursor.reloads=0;
    rpc_field_phase=UINT32_MAX;
    bank_a=(struct irq_bank){0,0}; // masked, with FIQ and an unrelated event already set
    bank_f.mask=IOMD_FIQ_FORCE_BIT;
    arm.event=4;
    sync_lines();
    unsigned seed=77;
    for (unsigned i=0;i<20000;i++) {
        seed=seed*1664525u+1013904223u;
        ticks+=i%500 ? seed%9000+1 : 1234567;
        rpc_irq77_settle(&p,origin+ticks);
        rpc_irq77_settle(&p,origin+ticks);
        rpc_sync(origin+ticks);
        assert(p.irq77.sync==i+1 && !p.irq77.raised && arm.event==6);
        assert(clocks[0].expiries==ticks/20000 && clocks[0].count==19999-ticks%20000);
        assert(clocks[1].expiries==ticks/65536 && clocks[1].count==65535-ticks%65536);
        assert(frame_edges==ticks*rate/200000 && cursor.reloads==frame_edges);
        assert(rpc_field_phase==ticks*rate%200000 && frame_ticks==rpc_field_phase/rate);
        assert(flyback==(frame_ticks<2000));
    }
    assert(p.irq77.timer0==clocks[0].expiries && p.irq77.timer1==clocks[1].expiries);
    assert(p.irq77.flyback==frame_edges && p.irq77.max_gap==1234567);
}

int main(void)
{
    options();
    image=calloc(1,ROM_WINDOW);
    main_ram=calloc(1,128*MIB);
    video=calloc(1,2*MIB);
    assert(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=1;
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    for (unsigned raw=0;raw<2;raw++)
        for (unsigned enabled=0;enabled<2;enabled++) publication(raw,enabled);
    stress(0);
    stress(1);
    free(video);
    free(main_ram);
    free(image);
    puts("PASS: v76/v77 frame IRQ delivery, PCM, both transports, 40000 masked 50/60 Hz stalls");
    return 0;
}
