// SPDX-License-Identifier: GPL-2.0-only
// Exercise the real frame publisher with guest VIDC20 registers, both DDR
// banks, the 2 MiB VRAM boundary and an independent scalar pixel reference.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>

enum { GUARD87=0x5ca1ed87 };
static uint32_t status87[1024]={0,IB_ID,0xc080,0x52504357};
static uint32_t packed87[2][IB_WORDS+1], idx87[2][SVGA_WORDS+1], rgb87[2][RGB_SVGA_WORDS+1];
static struct hdmi_port link87={
    .status=status87, .svga=1, .rgb_cap=1, .vidc16=1,
    .slot={packed87[0],packed87[1]}, .vga={idx87[0],idx87[1]}, .rgb={rgb87[0],rgb87[1]}
};

static void tick87(void)
{
    struct hdmi_port *p=&link87;
    unsigned ack=p->sent;
    status87[0]=((p->tick+1)<<24)|ack;
    hdmi_update(p,hdmi_ms());
    assert(!p->detached && p->sent && (!ack || ((p->sent^ack)&1)));
    assert(status87[IB_HEADER]==(p->transport|p->sent));
    for (unsigned bank=0; bank<2; ++bank) {
        assert(packed87[bank][IB_WORDS]==GUARD87);
        assert(idx87[bank][SVGA_WORDS]==GUARD87);
        assert(rgb87[bank][RGB_SVGA_WORDS]==GUARD87);
    }
}

static void set87(unsigned w, unsigned h, unsigned depth)
{
    unsigned code=depth==32 ? 6 : __builtin_ctz(depth);
    display.bounds=15;
    display.raw[0x83]=128;
    display.raw[0x84]=128+w;
    display.raw[0x93]=33;
    display.raw[0x94]=33+h;
    display.raw[0xe0]=0xe0001418|(code<<5);
    ++display.writes;
    video_ctrl=0x78;
    video_addr[1]=VRAM+w*h*depth/8-2048;
    video_addr[2]=video_addr[3]=VRAM;
    memset(vram_dirty,1,sizeof vram_dirty);
    ++vram_writes;
}

static uint32_t colour87(unsigned i)
{
    unsigned v=display.palette[i];
    return (v&255)*65536+(v&65280)+((v>>16)&255);
}

static void matrix87(void)
{
    static const unsigned modes[][2]={
        {160,256},{240,352},{256,192},{256,200},{256,212},{256,224},{256,240},{256,256},
        {320,200},{320,240},{320,250},{320,256},{320,480},{360,480},{384,288},{480,352},
        {512,384},{640,200},{640,240},{640,250},{640,256},{640,352},{640,400},{640,480},
        {640,512},{720,576},{768,288},{800,256},{800,300},{800,600},{896,352},{1024,768},
        {1056,250},{1056,256},{1152,864},{1152,896},{1280,720},{1280,960},{1280,1024},
        {1600,1200}
    };
    memset(video,255,2*MIB);
    unsigned count=0;
    for (unsigned i=0; i<sizeof modes/sizeof modes[0]; ++i) {
        unsigned w=modes[i][0], h=modes[i][1];
        for (unsigned d=1; d<=32 && w*h*d/8<=2*MIB; d*=2) {
            set87(w,h,d);
            tick87();
            assert(link87.width==w && link87.height==h && link87.bpp==d);
            unsigned bank=link87.sent&1;
            unsigned pen=d>8 ? 255 : (1u<<d)-1;
            int native=(w==640 && h==480) || (w==800 && h==600);
            int packed=h==256 && ((w==640 && d<=4) || (w==320 && (d==2 || d==4)));
            int large=w>=800 || h>480;
            unsigned pixels=large ? 800*600 : 640*480;
            if (packed) {
                assert(link87.transport==IB_MODE);
                assert((packed87[bank][0]&15)==pen);
                assert(packed87[bank][20480+pen]==colour87(pen));
            } else if (w==320 && h==480 && d==16) {
                assert(link87.transport==VIDC16_MODE && idx87[bank][0]==0xffffffff);
            } else if (d>8 || (large && !native)) {
                assert(link87.transport==(large ? RGB_SVGA_MODE : RGB_VGA_MODE));
                assert(rgb87[bank][pixels/2+(large ? 400 : 320)]==colour87(pen));
            } else {
                assert(link87.transport==(large ? SVGA_MODE : VGA_MODE));
                assert((idx87[bank][0]&255)==pen);
                assert(idx87[bank][pixels/4+pen]==colour87(pen));
            }
            ++count;
        }
    }
    printf("PASS: %u guest dimensions, %u depth combinations in 2 MiB VRAM\n",
           (unsigned)(sizeof modes/sizeof modes[0]),count);
}

static uint8_t input87[2*MIB];
static uint32_t decoded87[1600*1200];

// Decode the unsplit guest stream independently of the DMA and scaler.
static void decode87(unsigned pixels, unsigned d)
{
    for (unsigned i=0; i<pixels; ++i) {
        if (d<=8) {
            unsigned bit=i*d, index=(input87[bit/8]>>(bit%8))%(1u<<d);
            decoded87[i]=colour87(index);
        } else {
            unsigned raw=0;
            memcpy(&raw,input87+i*(d/8),d/8);
            unsigned r=display.palette[raw&255]&255;
            unsigned g=display.palette[(raw>>(d==16 ? 4 : 8))&255]&0xff00;
            unsigned b=display.palette[(raw>>(d==16 ? 8 : 16))&255]>>16;
            decoded87[i]=r*65536+g+(b&255);
        }
    }
}

static uint32_t blend87(uint32_t a, uint32_t b, unsigned f)
{
    unsigned out=0;
    for (unsigned shift=0; shift<24; shift+=8) {
        unsigned first=(a>>shift)&255, second=(b>>shift)&255;
        out|=((first*(256-f)+second*f+128)/256)<<shift;
    }
    return out;
}

static unsigned axis87(unsigned i, unsigned src, unsigned dst)
{
    unsigned centre=(i*256+128)*src/dst;
    return src>dst ? centre-128 : centre&~255u;
}

static void verify87(unsigned dw, unsigned dh)
{
    unsigned w=link87.width, h=link87.height;
    int large=link87.transport==RGB_SVGA_MODE;
    assert(large || link87.transport==RGB_VGA_MODE);
    unsigned width=large ? 800 : 640, height=large ? 600 : 480;
    uint32_t *dst=rgb87[link87.sent&1];
    unsigned left=(width-dw)/2, top=(height-dh)/2;
    for (unsigned y=0; y<height; ++y) {
        for (unsigned x=0; x<width; ++x) {
            if (x-left>=dw || y-top>=dh) {
                assert(!dst[y*width+x]);
                continue;
            }
            unsigned sx=axis87(x-left,w,dw), sy=axis87(y-top,h,dh);
            unsigned fx=sx%256, fy=sy%256;
            uint32_t *a=decoded87+w*(sy/256)+sx/256, *b=a+(fy ? w : 0);
            unsigned dx=fx!=0;
            uint32_t c=blend87(blend87(a[0],a[dx],fx),blend87(b[0],b[dx],fx),fy);
            assert(dst[y*width+x]==c);
        }
    }
}

static void image87(unsigned w, unsigned h, unsigned d, unsigned dw, unsigned dh, unsigned layout)
{
    unsigned bytes=w*h*d/8;
    assert(bytes<=sizeof input87 && w*h<=sizeof decoded87/sizeof decoded87[0]);
    set87(w,h,d);
    int dram=layout==2;
    uint32_t base=dram ? RAM+16*MIB-bytes : VRAM+(layout ? 2*MIB-32 : 0);
    uint32_t end=base+bytes, init=layout ? end-16 : base;
    video_addr[1]=end-(dram ? 16 : 2048);
    video_addr[2]=base;
    video_addr[3]=init;
    uint8_t *backing=(uint8_t *)(dram ? main_ram : video);
    for (unsigned i=0; i<bytes; ++i) {
        unsigned addr=init+i;
        if (addr>=end) addr=base+(addr-end);
        backing[dram ? addr-RAM : (addr-VRAM)%(2*MIB)]=input87[i];
    }
    decode87(w*h,d);
    tick87();
    assert(link87.bpp==d && link87.scaled && !link87.direct);
    verify87(dw,dh);
    tick87();
    assert(!memcmp(rgb87[0],rgb87[1],(link87.transport==RGB_SVGA_MODE ?
                   RGB_SVGA_WORDS : RGB_VGA_WORDS)*4));
    unsigned long long bytes_before=link87.bytes;
    tick87();
    assert(link87.bytes==bytes_before);
}

static void cursor87(void)
{
    image87(1024,768,8,800,600,0);
    // An isolated VRAM page update must invalidate both filter taps.
    unsigned pos=590*1024+503;
    input87[pos]^=251;
    writememfb(VRAM+pos,input87[pos]);
    decoded87[pos]=colour87(input87[pos]);
    tick87();
    verify87(800,600);
    tick87();
    verify87(800,600);
    // Partial left/top clip, then move to bottom/right and change bitmap
    // without touching the VIDC registers or the underlying framebuffer.
    cursor.addr=RAM;
    memset(main_ram,0x55,24);
    display.raw[0x50]=0x123456;
    display.raw[0x86]=128-29;
    display.raw[0x96]=33-1;
    display.raw[0x97]=33+2;
    ++display.writes;
    for (unsigned y=0; y<2; ++y)
        for (unsigned x=0; x<3; ++x) decoded87[y*1024+x]=0x563412;
    tick87();
    verify87(800,600);
    display.raw[0x86]=128+1022;
    display.raw[0x96]=33+767;
    display.raw[0x97]=33+770;
    ++display.writes;
    decode87(1024*768,8);
    decoded87[1024*768-1]=decoded87[1024*768-2]=0x563412;
    tick87();
    verify87(800,600);
    memset(main_ram,0,24);
    decode87(1024*768,8);
    tick87();
    verify87(800,600);
    cursor.addr=0;
    display.palette[5]^=0x123456;
    ++display.writes;
    decode87(1024*768,8);
    tick87();
    verify87(800,600);
    puts("PASS: dirty page, clipped cursor, bitmap and palette changes on scaled XGA");
}

static void invalid87(void)
{
    set87(1024,768,32); // too large for 2 MiB VRAM
    tick87();
    assert(!link87.bpp && link87.transport==RGB_SVGA_MODE);
    for (unsigned i=0; i<RGB_SVGA_WORDS; ++i) assert(!rgb87[link87.sent&1][i]);
    set87(1024,768,16);
    video_addr[1]-=16;
    tick87();
    assert(!link87.bpp);
    set87(1024,768,8);
    display.raw[0xe0]=0xe00014b8; // undefined depth code 5
    tick87();
    assert(!link87.bpp);
    set87(1026,768,1); // partial last byte
    tick87();
    assert(!link87.bpp);
    set87(1024,768,8);
    link87.svga=link87.rgb_cap=0;
    tick87();
    assert(link87.scaled && link87.bpp==8 && link87.transport==VGA_MODE);
    puts("PASS: oversize VRAM, short ring, reserved depth, fractional stride and old FPGA");
}

static void low87(void)
{
    set87(320,200,8);
    uint8_t *src=(uint8_t *)video;
    for (unsigned i=0;i<64000;++i) src[i]=(uint8_t)(i*13+i/320);
    tick87();
    assert(link87.scaled && link87.transport==VGA_MODE && link87.bpp==8);
    const uint32_t *frame=idx87[link87.sent&1];
    for (unsigned y=0;y<480;++y) {
        unsigned sy=(y*5+2)/12;
        for (unsigned x=0;x<640;++x)
            assert(((const uint8_t *)frame)[640*y+x]==src[320*sy+x/2]);
    }
    for (unsigned i=0;i<256;++i) assert(frame[76800+i]==colour87(i));
    puts("PASS: 320x200 C256 to 640x480, every pixel and palette entry");
}

int main(void)
{
    video=calloc(1,2*MIB);
    main_ram=calloc(1,16*MIB);
    assert(video && main_ram);
    for (unsigned i=0; i<2; ++i)
        packed87[i][IB_WORDS]=idx87[i][SVGA_WORDS]=rgb87[i][RGB_SVGA_WORDS]=GUARD87;
    for (unsigned i=0; i<256; ++i)
        display.palette[i]=((i*71)&255) | (((i*97)&255)<<8) | (((i*139)&255)<<16);
    for (unsigned i=0; i<sizeof input87; ++i) input87[i]=i*23+(i>>6)+(i>>13);
    matrix87();
    low87();
    image87(240,352,32,640,480,1);
    image87(320,240,32,640,480,0);
    image87(800,300,4,800,600,0);
    image87(360,480,16,640,480,1);
    image87(640,512,16,800,600,2);
    image87(1056,256,2,800,600,0);
    image87(1024,768,16,800,600,1);
    image87(1152,896,1,771,600,0);
    image87(1280,720,8,800,450,0);
    image87(1280,1024,4,750,600,0);
    image87(1600,1200,8,800,600,2);
    puts("PASS: full RGB reference, all depths, aspect, mirror, wrapped DMA and DRAM");
    cursor87();
    invalid87();
    free(video);
    free(main_ram);
    return 0;
}
