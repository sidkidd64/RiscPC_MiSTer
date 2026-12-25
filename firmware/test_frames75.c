// SPDX-License-Identifier: GPL-2.0-only
// A published ticket only becomes visible once ACKed. Compare each scan
// against the full previous output, independently of page and slot history.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>

enum { BYTES75=320*480*2 };
static uint32_t status75[1024]={0,IB_ID,[IB_HEADER]=VGA_MODE|(IB_MASK-1)};
static uint32_t bank75[2][VGA_WORDS], prev75[VGA_WORDS], oracle75[VGA_WORDS];
static struct hdmi_port link75={.status=status75,.vga={bank75[0],bank75[1]}};
static unsigned valid75;
static unsigned long long now75, since75, ack75;
static struct hdmi_motion expected75;

static void verify75(void)
{
    const struct hdmi_motion *s=&link75.motion;
    assert(s->first==expected75.first && s->repeat==expected75.repeat);
    assert(s->changed==expected75.changed && s->ms==expected75.ms);
    assert(s->peak_ms==expected75.peak_ms);
}

static void reset75(void)
{
    memset(&link75.motion,0,sizeof link75.motion);
    memset(&expected75,0,sizeof expected75);
}

static enum hdmi_delta update75(unsigned delay, int reset)
{
    struct hdmi_port *p=&link75;
    unsigned old=p->accepted;
    // Opposite bank, including wrap. No counts at publication.
    status75[0]=((p->tick+1)<<24)|old;
    hdmi_update(p,now75);
    assert(p->sent!=old && (!old || ((old^p->sent)&1)));
    assert(p->accepted==old && !p->detached);
    verify75();
    unsigned ticket=p->sent;
    uint32_t *r=bank75[ticket&1];
    enum hdmi_delta outcome=HDMI_OTHER;
    if (p->bpp==16) {
        assert(p->transport==VGA_MODE && p->scaled && p->width==320 && p->height==480);
        assert(vidc_scaled(oracle75)==16 && !memcmp(r,oracle75,sizeof oracle75));
        outcome=!valid75 ? HDMI_FIRST :
                memcmp(r,prev75,640*480) ? HDMI_CHANGED : HDMI_REPEAT;
        memcpy(prev75,r,sizeof prev75);
    }
    // A missed ACK at another heartbeat cannot trigger publication or
    // charge a repeat. The ACK itself can arrive with no new heartbeat.
    if (delay>17) {
        status75[0]=((p->tick+1)<<24)|old;
        hdmi_update(p,now75+16);
        assert(p->sent==ticket && p->accepted==old);
        verify75();
    }
    if (reset) reset75();
    now75+=delay;
    status75[0]=(p->tick<<24)|ticket;
    hdmi_update(p,now75);
    assert(p->accepted==ticket && p->sent==ticket);
    if (outcome==HDMI_FIRST) {
        ++expected75.first;
        since75=now75;
    } else if (outcome!=HDMI_OTHER) {
        expected75.ms+=now75-ack75;
        if (now75-since75>expected75.peak_ms) expected75.peak_ms=now75-since75;
        if (outcome==HDMI_CHANGED) { ++expected75.changed; since75=now75; }
        else ++expected75.repeat;
    }
    valid75=outcome!=HDMI_OTHER;
    ack75=now75;
    verify75();
    hdmi_update(p,now75);
    verify75();
    return outcome;
}

static void mode75(uint32_t base)
{
    display.bounds=15;
    display.raw[0x83]=128; display.raw[0x84]=448;
    display.raw[0x93]=33; display.raw[0x94]=513;
    display.raw[0xe0]=0xe000149c;
    display.writes++;
    video_ctrl=0x78;
    video_addr[1]=base+BYTES75-vidc_transfer(base);
    video_addr[2]=video_addr[3]=base;
}

int main(void)
{
    video=calloc(1,2*MIB);
    main_ram=calloc(1,16*MIB);
    assert(video && main_ram);
    for (unsigned i=0;i<256;i++) display.palette[i]=i*0x010101u;
    mode75(VRAM);
    assert(update75(17,0)==HDMI_FIRST && link75.sent==IB_MASK);
    uint64_t before=link75.bytes;
    assert(update75(17,0)==HDMI_REPEAT && link75.sent==2);
    assert(link75.bytes>before); // second-slot catch-up writes an identical image
    writememfb(VRAM,32);
    assert(update75(17,0)==HDMI_CHANGED);
    before=link75.bytes;
    writememfb(VRAM,0);
    assert(update75(17,0)==HDMI_CHANGED);
    assert(link75.bytes==before); // A/B/A returns to an already current slot
    writememfb(VRAM,1);
    assert(update75(50,0)==HDMI_REPEAT); // RGB332 hides the low red bit
    display.palette[1]^=1; display.writes++;
    assert(update75(16,1)==HDMI_REPEAT && link75.motion.peak_ms==66);
    display.palette[1]^=0xe0; display.writes++;
    assert(update75(17,0)==HDMI_CHANGED && link75.motion.peak_ms==83);
    display.palette[222]^=0xffffff; display.writes++;
    assert(update75(17,0)==HDMI_REPEAT); // unused component
    writememfb(VRAM+BYTES75-1,255);
    assert(update75(16,0)==HDMI_CHANGED); // last pixel
    assert(update75(17,0)==HDMI_REPEAT);

    cursor.addr=RAM;
    display.raw[0x86]=128;
    display.raw[0x96]=33; display.raw[0x97]=36;
    display.raw[0x50]=0x50ffffff;
    display.writes++;
    main_ram[0]=1;
    assert(update75(16,0)==HDMI_CHANGED);
    writememfb(VRAM,32);
    assert(update75(17,0)==HDMI_REPEAT); // pixel hidden behind pointer
    main_ram[0]=4;
    assert(update75(17,0)==HDMI_CHANGED); // cursor bitmap changed in RAM
    cursor.addr=0;
    assert(update75(17,0)==HDMI_CHANGED);
    display.raw[0x84]=768; display.raw[0xe0]=0xe0001474; display.writes++;
    assert(update75(17,0)==HDMI_OTHER);
    mode75(VRAM);
    assert(update75(200,1)==HDMI_FIRST && !link75.motion.ms);
    video_ctrl=0;
    assert(update75(17,0)==HDMI_OTHER);
    mode75(VRAM);
    assert(update75(17,0)==HDMI_FIRST);
    mode75(VRAM+2*MIB);
    assert(update75(17,0)==HDMI_REPEAT);
    mode75(VRAM+11);
    assert(update75(17,0)==HDMI_CHANGED);
    assert(update75(17,0)==HDMI_REPEAT);
    memcpy((uint8_t*)main_ram+16*MIB-BYTES75,(uint8_t*)video+11,BYTES75);
    mode75(RAM+16*MIB-BYTES75);
    assert(update75(17,0)==HDMI_REPEAT);
    ((uint8_t*)main_ram)[16*MIB-1]=255;
    assert(update75(17,0)==HDMI_CHANGED);

    mode75(VRAM);
    unsigned seed=123123;
    for (unsigned i=0;i<300;i++) {
        seed=1664525u*seed+1013904223u;
        unsigned offset=seed%BYTES75;
        if (i%7) writememfb(VRAM+offset,seed>>24);
        else if (i%3) { display.palette[seed&255]^=seed; display.writes++; }
        update75(i%10 ? 17 : 32, !(i%37));
    }
    puts("PASS: ACK-only changes, A/B/A, slot catch-up, RGB332, cursor, mode reset, wrap and 300 mixed updates");
    free(main_ram);
    free(video);
    return 0;
}
