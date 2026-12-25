// SPDX-License-Identifier: GPL-2.0-only
// Rendering pauses are elapsed host time. They cannot prove that the
// emulated IRQ handler finished editing a sound bank.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>

static uint32_t ring74[PCM_FRAMES], status74[1024]={0,IB_ID};
static uint32_t image74[2][VGA_WORDS];
static struct rpc_audio a;
static struct hdmi_port p={.audio=&a, .status=status74, .vga={image74[0],image74[1]}};

int main(void)
{
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    arm.mode=16|SUPERVISOR;
    main_ram=calloc(1,65536);
    video=calloc(1,2*MIB);
    assert(main_ram && video);
    rpc_audio_start(&a,ring74,status74,0);
    sd0.initialized=1;
    sd0.control=0x20;
    sd0.hz=20833;
    hdmi_audio_begin(&p);
    assert(!p.render_active);
    sd0.hz=41666;
    rpc_realtime=0;
    hdmi_audio_begin(&p);
    assert(!p.render_active);
    rpc_realtime=1;
    a.delay=0;
    a.generation=sd0.generation;
    a.serial=1;
    a.hz=41666;
    a.remaining=440;
    a.hold=480;
    a.probed=1;
    hdmi_audio_at(&p,249);
    assert(!p.render_polls && !a.tick);
    // A bank one millisecond short of its deadline must not appear
    // settled just because a renderer poll ran before the 2 ms guard.
    // Once settled before the pause, a timely snapshot remains legal.
    for (unsigned ready=0;ready<2;++ready) {
        struct rpc_audio test=a;
        struct hdmi_port panel={.audio=&test,.render_start=18000};
        test.tick=18000;
        test.stable=ready ? 16500 : 18000;
        test.probed=1;
        test.credit=432;
        test.remaining=512; // 10 ms hold, enough data to avoid an IRQ in this subtest
        hdmi_audio_at(&panel,20000);
        assert(test.captured==ready && test.written==48 && !test.gaps);
        if (!ready) {
            assert(test.stable==20000 && test.hold && test.credit==480);
            hdmi_audio_at(&panel,21700);
            assert(!test.captured && test.stable==21700);
            rpc_audio_tick(&test,23200);
            assert(test.captured==1 && !test.forced);
        }
        assert(!sd0.swaps);
    }
    // 14 ms, longer than 440 source frames but each slice < 2 ms.
    for (unsigned i=1;i<=14;i++) hdmi_audio_at(&p,2000*i);
    assert(a.stable==28000 && a.captured==0 && a.hold==480 && !a.gaps);
    assert(a.written==672 && !a.carry && !a.dropped && a.tick_max==2000);
    assert(p.render_polls==14 && !sd0.swaps && a.credit==480 && a.debt==192);
    main_ram[0]=1;
    rpc_audio_tick(&a,28500);
    assert(!a.captured && a.revised==1 && a.stable==28500);
    rpc_audio_tick(&a,30000);
    assert(a.captured==1 && sd0.swaps==1 && a.written==720);
    assert(sd0.status & IOMD_DMA_STATUS_INTERRUPT);
    // Real accounting must preserve both a FIFO underrun and a long stall.
    a.playing=1;
    a.queued=a.nonzero=0;
    a.last_input=30000;
    hdmi_audio_at(&p,82000);
    assert(a.gaps==1 && a.dropped==288 && a.tick_max==52000);
    // Exercise both bank publications and the old fast-desktop gate.
    sd0.status=IOMD_DMA_STATUS_INTERRUPT;
    display.bounds=15;
    display.raw[0x84]=320;
    display.raw[0x94]=480;
    display.raw[0xe0]=0xe000149c;
    video_ctrl=0x78;
    video_addr[2]=video_addr[3]=VRAM;
    video_addr[1]=VRAM+320*480*2-vidc_transfer(VRAM);
    for (unsigned i=1;i<=3;i++) {
        unsigned long long t=rpc_now();
        rpc_audio_start(&a,ring74,status74,t-1000);
        unsigned prev=p.render_polls;
        if (i==3) sd0.hz=20833;
        status74[0]=(i<<24)|p.sent;
        hdmi_update(&p,t/2000);
        assert(p.sent && p.scaled && !p.render_active);
        if (i<3) assert(p.render_polls>prev && a.tick>=t);
        else assert(p.render_polls==prev && a.tick==t-1000);
    }
    assert(p.scale_full==1 && p.scale_skip==2);
    puts("PASS: elapsed PCM, bank stability, IRQ, true gap, stall and both video banks");
    free(main_ram);
    free(video);
    return 0;
}
