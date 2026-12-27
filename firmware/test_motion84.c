// SPDX-License-Identifier: GPL-2.0-only
// Synthetic 16-bit guest, real IOMD writes and two raw publication banks.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>

enum { PAGE84=320*480*2 };
static uint32_t status84[1024]={0,IB_ID,[IB_HEADER]=VIDC16_MODE|(IB_MASK-1)};
static uint32_t banks84[2][VIDC16_WORDS];
static struct hdmi_port p84={.status=status84,.vidc16=1,.rgb_cap=1,.svga=1,
                             .vga={banks84[0],banks84[1]}};
static unsigned long long ms84=UINT32_MAX-30ull;

static void init84(uint32_t addr) { io_access(0x032001dc,1,addr); }

static void poll84(unsigned tick,unsigned dt,int ack)
{
    unsigned sent=p84.sent, expected=ack ? sent : p84.accepted;
    status84[0]=(tick<<24)|expected;
    hdmi_update(&p84,ms84+=dt);
    assert(!p84.detached && p84.accepted==expected);
    if (!ack && sent) assert(p84.sent==sent);
}

int main(void)
{
    struct hdmi_motion84 *m=&p84.motion84;
    struct rpc_scene75 scene={.active=1,.signal=1};
    video=calloc(1,2*MIB);
    assert(video);
    video[PAGE84/4]=0xffff;
    for (unsigned i=0;i<256;i++) display.palette[i]=i*0x010101u;
    display.bounds=15;
    display.raw[0x83]=128; display.raw[0x84]=448;
    display.raw[0x93]=33; display.raw[0x94]=513;
    display.raw[0xe0]=0xe000149c;
    video_ctrl=0x78;
    uint32_t a=VRAM,b=VRAM+PAGE84;
    io_access(0x032001d4,1,a+2*PAGE84-vidc_transfer(a));
    io_access(0x032001d8,1,a);
    init84(a);
    vidinit_changes84=UINT32_MAX;
    poll84(253,0,0); // capture A
    assert(p84.sent==IB_MASK && p84.delta==HDMI_FIRST);
    init84(a|0x40000007); // flag and masked-off low bits
    assert(io_access(0x032001dc,0,0)==(a|0x40000000));
    assert(vidinit_changes84==UINT32_MAX);
    init84(b); init84(b);
    assert(!vidinit_changes84);
    poll84(254,17,1); // ACK A, capture B, ticket wraps
    assert(p84.sent==2 && p84.delta==HDMI_CHANGED && p84.motion.first==1);
    assert(!m->vidinit && !m->ack_max_ms);
    init84(a); init84(b); init84(a);
    poll84(255,17,1); // ACK B, capture A after three address changes
    assert(m->vidinit==1 && !m->multi && !m->between && !m->same_addr);
    assert(m->ack_max_ms==17 && !m->vb_extra && !m->vb_unknown);
    poll84(0,16,0); // extra vblank while waiting, no new count
    assert(m->vidinit==1 && p84.motion.changed==1 && !m->vb_extra);
    rpc_motion75_report(&p84,&scene);
    assert(!m->vidinit && !m->ack_max_ms);
    writememfb(a,0x33); // modifies A after capture, before ACK
    poll84(1,17,1);
    assert(m->vidinit==3 && m->multi==1 && m->between==2);
    assert(m->ack_max_ms==33 && m->ack_gt25==1 && m->vb_extra==1 && !m->vb_unknown);
    assert(!m->same_addr && p84.motion.changed==1 && p84.delta==HDMI_CHANGED);
    poll84(2,17,1);
    assert(m->same_addr==1 && p84.motion.changed==2);
    init84(b); init84(a); // A -> B -> A, same visible result
    poll84(3,16,1);
    assert(m->vidinit==3 && p84.delta==HDMI_REPEAT);
    poll84(4,17,1);
    assert(m->vidinit==5 && m->multi==2 && m->between==3);
    assert(m->same_addr==1 && p84.motion.repeat==2);
    rpc_motion75_report(&p84,&scene);

    video_ctrl=0;
    poll84(5,16,1);
    assert(p84.delta==HDMI_OTHER);
    init84(b); init84(a); init84(b);
    video_ctrl=0x78;
    poll84(6,17,1);
    assert(p84.delta==HDMI_FIRST);
    poll84(7,17,1); // new mode establishes fresh reference
    assert(!m->vidinit && !m->multi && m->ack_max_ms==16 && !m->vb_extra);

    // Conservative treatment of ambiguous heartbeat deltas.
    hdmi_motion_ack84(&p84,7,ms84+25);
    assert(m->vb_unknown==1 && !m->ack_gt25);
    hdmi_motion_ack84(&p84,20,ms84+4500);
    assert(m->vb_unknown==2 && m->ack_gt25==1 && !m->vb_extra);
    free(video);
    puts("PASS: ACK-aligned VIDINIT changes, same-address edits, vblank gaps, wraps and mode boundaries");
    return 0;
}
