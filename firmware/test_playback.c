// SPDX-License-Identifier: GPL-2.0-only
// Fifty seconds of deterministic serial DMA and changing guest rates.
// Hold ten bank responses back deliberately in the second run.
#define main firmware_main
#include "icebird.c"
#undef main
#include "rpc_stream.h"
#undef NDEBUG
#include <assert.h>

int main(int argc, char **argv)
{
    int stress=argc>=2 && !strcmp(argv[argc-1],"--stall");
    int idle=argc>=2 && !strcmp(argv[1],"--idle");
    unsigned fast_at=idle ? 9000 : 1000;
    rpc_input_reset();
    rpc_batch.trace=0;
    rpc_realtime=rpc_pcm_live=1;
    arm.mode=16|SUPERVISOR;
    rpc_profile=&rpc_profiles[0];
    main_ram=calloc(1,65536);
    assert(main_ram);
    sd0.logs=36;
    video_write(0x03400000,0xb000000a);
    video_write(0x03400000,0xb1000003);
    assert(sd0.hz==20833);
    uint32_t ring[PCM_FRAMES]={0}, control[PCM_CONTROL+1]={0};
    struct rpc_audio a;
    rpc_audio_start(&a,ring,control,0);
    uint64_t now=0, next_io=0;
    rpc_last_tick=0;
    rpc_cadence_start(now);
    assert(cadence.enabled);
    probe_running=idle;
    video_ctrl=0x20;
    display.bounds=15;
    display.raw[0xe0]=0xe000146c; // Exercise the indexed desktop cadence during --idle.
    display.raw[0x84]=640; display.raw[0x94]=480;
    rpc_field_phase=frame_edges=frame_ticks=flyback=0;
    clocks[0]=(struct countdown){19999,15500,2,0};
    clocks[1]=(struct countdown){65535,8191,3,0};
    bank_a.mask=0;
    bank_a.status=0;
    bank_dma.mask=IOMD_IRQDMA_SOUND_0;
    sync_lines();
    struct rpc_stream_policy p={0};
    unsigned transitions=0, mode=0, began=0, ended=0, sampled=0, onset=0;
    unsigned skipped=0, read=0, sum=1, skipped_active=0, seed=121121;
    unsigned high=0;
    sound_io(0x190,1,0xb0);
    while(now<50000*2000u) {
        seed=1664525u*seed+1013904223u;
        now+=20+seed%21;
        unsigned ms=now/2000;
        unsigned loud=ms>=41000 && ms<49000;
        unsigned fast=ms>=fast_at && ms<49000;
        if(fast!=high) {
            sd0.hz=fast ? 41666:20833;
            high=fast;
        }
        if((sd0.status & IOMD_DMA_STATUS_INTERRUPT) &&
           (!loud || !stress || ms%800>=90)) {
            unsigned b=sd0.status & IOMD_DMA_STATUS_BUFFER;
            unsigned base=0x6000 + b*4096;
            unsigned bankframes=high ? 440:220;
            for (unsigned i=0;i<bankframes;i++)
                main_ram[base/4+i]=loud ? ((i%50<25)?0x20001000u:0xe0001000u):0;
            sound_io(0x180+8*b,1,RAM+base);
            sound_io(0x184+8*b,1,bankframes*4-16);
        }
        if(rpc_cadence_skip()) {
            skipped++;
            if(a.playing||a.queued||a.fade_out||a.retry) skipped_active++;
            continue;
        }
        rpc_cadence_audio(&a,now);
        rpc_sync(now);
        rpc_cadence_next(now,next_io,&a);
        while(read<a.written) {
            uint32_t sample=ring[read++&(PCM_FRAMES-1)];
            if(sample && !onset) onset=ms;
            sum=sum*33+sample;
        }
        if(now<next_io) continue;
        next_io=now+2000;
        unsigned hz=sd0.initialized && (sd0.control&0x20) && a.serial ? a.hz : 0;
        unsigned detected=rpc_stream_detect(&p,ms,ms<49000 ? 1:2,hz,a.captured,(uint32_t)a.audible);
        if(detected!=mode) {
            if(detected) began=ms;
            else ended=ms;
            transitions++;
            mode=detected;
            cadence.remaining=0;
            rpc_stream_mode(detected);
            assert(rpc_stream_active==detected);
        }
        if(loud && !mode) sampled++;
    }
    printf("active %u..%u ms transitions=%u calls_without_stream=%u onset=%u ms frames=%u gaps=%u active_skipped=%u idle_skipped=%u hash=%08x\n",began,ended,transitions,sampled,onset,read,a.gaps,skipped_active,skipped,sum);
    assert(skipped>0 && skipped_active==0);
    assert(transitions==2 && !sampled && !mode && began>fast_at && began<fast_at+60 && ended>=49230 && ended<49300);
    assert(read==2399996 && a.gaps==(stress ? 10 : 0));
    if (idle) {
        printf("Idle handoff early_pcm=%u\n",cadence.stats.early_pcm);
        assert(!!cadence.stats.early_pcm==!!cadence.idle_pcm);
        assert(onset==41044 && sum==(stress ? 0x170a52bdu : 0x6562b1c6u));
    } else assert(sum==(stress ? 0xb04eeceeu : 0x1fc48b7au));
    puts("PASS: serial sound, 440-frame source banks, host timing and profile changes");
    free(main_ram);
}
