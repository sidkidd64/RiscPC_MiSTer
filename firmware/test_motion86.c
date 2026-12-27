// SPDX-License-Identifier: GPL-2.0-only
// Exercise both VIDC16 banks and the real IOMD write and ACK paths.
// Origins, packet tickets and the vertical field counter wrap separately.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>

enum { BYTES86=320*480*2, A86=VRAM, B86=VRAM+BYTES86 };
static uint32_t status86[1024]={0,IB_ID,[IB_HEADER]=VIDC16_MODE|(IB_MASK-1)};
static uint32_t bank86[2][VIDC16_WORDS];
static struct hdmi_port p86={.status=status86,.svga=1,.rgb_cap=1,.vidc16=1,
                             .tick=252,.vga={bank86[0],bank86[1]}};
static const uint64_t base86=UINT32_MAX-1025ull;
static uint32_t digest86,frames86;

static void init86(uint32_t addr) { io_access(0x032001dc,1,addr); }

static void capture86(uint32_t addr,unsigned ms,enum hdmi_delta expected)
{
    init86(addr);
    status86[0]=((p86.tick+1)<<24)|p86.accepted;
    hdmi_update(&p86,base86+ms-4);
    assert(p86.sent!=p86.accepted && !p86.detached && p86.delta==expected);
    assert(p86.transport==VIDC16_MODE);
    const uint32_t *frame=bank86[p86.sent&1];
    assert(!memcmp(frame,(uint8_t*)video+((addr&0x1fffffffu)-VRAM),BYTES86));
    for (unsigned i=0;i<256;i++)
        assert(frame[VIDC16_PIXELS+i]==(display.palette[i]&0xffffff));
    for (unsigned i=0;i<VIDC16_WORDS;i++) digest86=digest86*33u+frame[i];
    ++frames86;
}

static void ack86(unsigned ms)
{
    status86[0]=(p86.tick<<24)|p86.sent;
    hdmi_update(&p86,base86+ms);
    assert(p86.sent==p86.accepted && p86.acknowledgements==frames86);
#ifdef RPC_MOTION86
    const struct hdmi_motion86 *m=&p86.motion86;
    assert(m->steady_same+m->flip_same==p86.motion.repeat);
    assert(m->steady_change+m->flip_change==p86.motion.changed);
    assert(m->roundtrip<=m->steady_change+m->steady_same);
    assert(m->end-m->start==m->peak);
#endif
}

int main(void)
{
    video=calloc(1,2*MIB);
    assert(video);
    for (unsigned i=0;i<256;i++) display.palette[i]=i*0x010101u;
    display.bounds=15;
    display.raw[0x83]=128; display.raw[0x84]=448;
    display.raw[0x93]=33; display.raw[0x94]=513;
    display.raw[0xe0]=0xe000149c;
    video_ctrl=0x78;
    io_access(0x032001d4,1,A86+2*BYTES86-vidc_transfer(A86));
    io_access(0x032001d8,1,A86);
    struct rpc_scene75 s={0};
    rpc_scene75_update(&p86,&s,base86,0,1);
    capture86(A86,17,HDMI_FIRST);
    ack86(17);
    rpc_scene75_update(&p86,&s,base86+1000,1,1);
    capture86(B86,1010,HDMI_REPEAT);
    ack86(1010);
    capture86(A86,1027,HDMI_REPEAT);
    init86(B86);
    writememfb(A86,1); // later than capture, earlier than ACK
    ack86(1027);
    capture86(A86,1044,HDMI_CHANGED); // captured A, with a round trip via B
    ack86(1044);
    capture86(A86|0x40000000u,1061,HDMI_REPEAT);
    ack86(1061);
    capture86(B86,1078,HDMI_CHANGED); // no dirty bits in B
    ack86(1078);
    assert(p86.motion.peak_ms==1027 && p86.motion84.vidinit==5);
#ifdef RPC_MOTION86
    const struct hdmi_motion86 *m=&p86.motion86;
    assert(m->flip_same==2 && m->flip_change==1);
    assert(m->steady_change==1 && m->steady_same==1 && m->roundtrip==1);
    assert(!m->start && m->peak==44 && m->end==44);
#endif
    rpc_motion75_report(&p86,&s);

    writememfb(A86,0);
    unsigned long long before=p86.scale_pixels;
    unsigned ms=1078;
    for (unsigned i=0;i<180;i++) {
        ms+=17;
        capture86(i&1 ? B86 : A86,ms,HDMI_REPEAT);
        ack86(ms);
        if (i==119) rpc_motion75_report(&p86,&s);
    }
    printf("Flip86 equal=180 pixels=%llu\n",p86.scale_pixels-before);
#ifdef RPC_MOTION86
    assert(p86.scale_pixels==before);
    assert(m->flip_same==60 && m->start==78 && m->end==3138 && m->peak==3060);
#endif
    rpc_motion75_report(&p86,&s);
    // New raw codes can still have the same final colour. Later change the
    // palette on a page flip and require the affected bank to catch up.
    writememfb(A86,1);
    display.palette[1]&=0xffff00;
    display.writes++;
    capture86(A86,ms+=17,HDMI_REPEAT);
    ack86(ms);
    writememfb(B86,1);
    display.palette[1]|=1;
    display.writes++;
    capture86(B86,ms+=17,HDMI_CHANGED);
    ack86(ms);
    // Alternating sparse edits, including the last byte of a page and
    // the final page. The selected DDR slot must always equal live VRAM.
    for (unsigned j=0;j<128;j++) {
        uint32_t addr=(j&1) ? B86 : A86;
        writememfb(addr+BYTES86-1,j+1);
        writememfb(addr+((j*139)%299)*1024+1023,j+11);
        capture86(addr,ms+=17,HDMI_CHANGED);
        ack86(ms);
    }
    rpc_scene75_update(&p86,&s,base86+ms+2,2,0);
    assert(!s.active);
    capture86(B86,ms+=200000,HDMI_REPEAT);
    ack86(ms);
    rpc_motion75_report(&p86,&s); // waiting outside playback
    rpc_scene75_update(&p86,&s,base86+ms+1,3,1);
    capture86(B86,ms+=17,HDMI_REPEAT);
    ack86(ms);
#ifdef RPC_MOTION86
    assert(m->start==0 && m->peak==16 && m->end==16 && m->steady_same==1);
#endif
    rpc_scene75_update(&p86,&s,base86+ms+2,3,0);
    printf("PASS: %u motion frames, two banks, flips, palette and timed holds digest=%08x\n",
           frames86,digest86);
    free(video);
    return 0;
}
