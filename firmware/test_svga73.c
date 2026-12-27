// SPDX-License-Identifier: GPL-2.0-only
// Exercise both acknowledged DDR banks through the real publication path.
// Pixel references decode the raw, pre-DMA guest bytes independently.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>

enum { GUARD = 0x74657374 };
static uint32_t status73[1024] = {0,IB_ID,0xc000,SVGA_PROFILE_ID};
static uint32_t indexed[2][SVGA_WORDS+1], rgb[2][RGB_SVGA_WORDS+1];
static uint8_t source[RGB_SVGA_WORDS*4];
static struct hdmi_port link73 = {
    .status=status73, .svga=1, .rgb_cap=1,
    .vga={indexed[0],indexed[1]}, .rgb={rgb[0],rgb[1]}
};

static void tick73(void)
{
    struct hdmi_port *p=&link73;
    unsigned ack=p->sent;
    status73[0]=((p->tick+1)<<24) | ack;
    hdmi_update(p,hdmi_ms());
    assert(!p->detached && p->sent && (!ack || ((p->sent^ack)&1)));
    assert(status73[IB_HEADER]==(p->transport|p->sent));
    for (unsigned bank=0;bank<2;++bank) {
        assert(indexed[bank][SVGA_WORDS]==GUARD);
        assert(rgb[bank][RGB_SVGA_WORDS]==GUARD);
    }
}

static void check_frame(unsigned width, unsigned depth)
{
    struct hdmi_port *p=&link73;
    unsigned height=width==800 ? 600 : 480;
    unsigned bank=p->sent&1, n=width*height;
    assert(p->width==width && p->height==height && p->bpp==depth && !p->scaled);
    if (depth<=8) {
        assert(p->transport==(width==800 ? SVGA_MODE : VGA_MODE));
        uint8_t *dst=(uint8_t *)indexed[bank];
        for (unsigned i=0;i<n;++i) {
            unsigned bit=i*depth;
            assert(dst[i]==((source[bit/8]>>(bit&7))&((1u<<depth)-1)));
        }
        for (unsigned i=0;i<256;++i) {
            uint32_t c=display.palette[i];
            uint32_t ref=((c&255)<<16) | (c&0xff00) | ((c>>16)&255);
            assert(indexed[bank][n/4+i]==ref);
        }
    } else {
        assert(p->transport==(width==800 ? RGB_SVGA_MODE : RGB_VGA_MODE));
        for (unsigned i=0;i<n;++i) {
            uint32_t v=0;
            memcpy(&v,source+i*(depth/8),depth/8);
            unsigned r=display.palette[v&255]&255;
            unsigned g=(display.palette[(v>>(depth==16 ? 4 : 8))&255]>>8)&255;
            unsigned b=(display.palette[(v>>(depth==16 ? 8 : 16))&255]>>16)&255;
            assert(rgb[bank][i]==((r<<16)|(g<<8)|b));
        }
    }
}

static void mode73(unsigned w, unsigned code, unsigned layout)
{
    unsigned h=w==800 ? 600 : 480, depth=code==6 ? 32 : 1u<<code;
    unsigned bytes=w*h*depth/8;
    display.bounds=15;
    display.raw[0x83]=128;
    display.raw[0x84]=128+w;
    display.raw[0x93]=33;
    display.raw[0x94]=33+h;
    display.raw[0xe0]=0xe0001418|(code<<5);
    display.writes++;
    video_ctrl=0x78;
    int dram=layout==2;
    uint32_t base=dram ? RAM+16*MIB-bytes : VRAM+(layout ? 2*MIB-32 : 0);
    uint32_t end=base+bytes, init=layout ? end-16 : base;
    video_addr[1]=end-(dram ? 16 : 2048);
    video_addr[2]=base;
    video_addr[3]=init;
    // At layout 1 split the first span at VIDEND, then at the VRAM mirror.
    uint8_t *backing=(uint8_t *)(dram ? main_ram : video);
    for (unsigned i=0;i<bytes;++i) {
        unsigned addr=init+i;
        if (addr>=end) addr=base+(addr-end);
        backing[dram ? addr-RAM : (addr-VRAM)%(2*MIB)]=source[i];
    }
    memset(vram_dirty,1,sizeof vram_dirty);
    ++vram_writes;
    tick73();
    check_frame(w,depth);
    tick73();
    check_frame(w,depth);
    unsigned long long bytes_before=link73.bytes;
    tick73();
    assert(link73.bytes==bytes_before && !link73.rgb_pixels);
    if (!layout || dram) {
        unsigned off=depth==32 ? bytes-2 : bytes-1;
        source[off]^=0x9d;
        if (dram) ((uint8_t *)main_ram)[base-RAM+off-16]=source[off];
        else writememfb(VRAM+off,source[off]);
        tick73();
        check_frame(w,depth);
        if (depth>8) assert(link73.rgb_pixels && link73.rgb_pixels<=512);
        tick73();
        check_frame(w,depth);
    }
    // Both ends of the SVGA palette straddle a 1 KiB boundary.
    display.palette[0]^=0x134fac;
    display.palette[255]^=0x8abc21;
    ++display.writes;
    tick73();
    check_frame(w,depth);
    if (depth>8) assert(link73.rgb_pixels==w*h);
    tick73();
    check_frame(w,depth);
}

static void pointer73(unsigned code)
{
    unsigned n=800*600, depth=code==6 ? 32 : 1u<<code;
    mode73(800,code,0);
    display.raw[0x86]=128+799;
    display.raw[0x96]=33+599;
    display.raw[0x97]=33+601;
    display.raw[0x50]=depth==8 ? display.palette[7] : 0x50123456;
    display.writes++;
    cursor.addr=RAM;
    memset(main_ram,0x55,16);
    tick73();
    unsigned bank=link73.sent&1;
    if (depth==8) {
        assert(((uint8_t *)indexed[bank])[n-1]==7);
        assert(indexed[bank][n/4]==vidc_rgb(display.palette[0]));
    } else assert(rgb[bank][n-1]==0x563412);
    // Shape changes need no VRAM stores or register writes.
    memset(main_ram,0,16);
    tick73();
    check_frame(800,depth);
    tick73();
    check_frame(800,depth);
    cursor.addr=0;
    tick73();
    check_frame(800,depth);
}

static void check_profile(void)
{
    assert(hdmi_caps(status73,255)==0xc000);
    assert(!setenv("RISCPC_TEST82","1",1));
    assert(!hdmi_caps(status73,255));
    status73[2]=0xc0ff;
    status73[3]=0x52504352;
    assert(hdmi_caps(status73,255)==0xc080);
    status73[3]=0x52504348;
    status73[2]=0xffff;
    assert(hdmi_caps(status73,255)==0xc080);
    assert(!hdmi_caps(status73,0));
    status73[3]=0x52504357;  // RPCW, same framebuffer transport as RPCH
    assert(hdmi_caps(status73,255)==0xc080);
    assert(!hdmi_caps(status73,0));
    status73[3]=0x52504344;  // RPCD uses the same framebuffer and caps
    assert(hdmi_caps(status73,255)==0xc080);
    assert(!hdmi_caps(status73,0));
    status73[3]=0x5250434d; // RPCM implies VIDC16, both MIDI states
    assert(hdmi_caps(status73,255)==0xc080);
    status73[2]&=~0x80u;
    assert(hdmi_caps(status73,255)==0xc080);
    status73[0]=1u<<24;
    assert(!hdmi_caps(status73,255));
    status73[0]=0;
    assert(!unsetenv("RISCPC_TEST82"));
    assert(!hdmi_caps(status73,255));
    status73[2]=0xc000;
    status73[3]=SVGA_PROFILE_ID;
    assert(!hdmi_caps(status73,0));
    status73[3]=0;
    assert(!hdmi_caps(status73,255));
    status73[3]=SVGA_PROFILE_ID;
    status73[0]=1u<<24;
    assert(!hdmi_caps(status73,255));
    status73[0]=0;
    const char map[]="00000000-33ffffff : System RAM\n345d4000-345dffff : System RAM\n";
    FILE *f=fmemopen((void *)map,sizeof map-1,"r");
    assert(f && !hdmi_check_ram(f));
    fclose(f);
    puts("PASS: stale, torn and missing profiles rejected, high DDR RAM overlap blocked");
}

static void windows73(void)
{
    struct rpc_window w={.phase=2};
    struct hdmi_port p={.width=640,.height=480,.bpp=8,.acknowledgements=10,.transport=VGA_MODE};
    rpc_realtime=wimp_init=wimp_idle=1;
    rpc_measure(&w,&p,1000);
    assert(w.ms==1000);
    p.width=800;
    p.height=600;
    p.transport=SVGA_MODE;
    rpc_measure(&w,&p,30999);
    assert(!w.ms);
    rpc_measure(&w,&p,31000);
    assert(w.ms==31000);
    p.acknowledgements+=1800;
    rpc_batch.completed+=150000000;
    rpc_measure(&w,&p,61000);
    assert(w.ms==61000);
    p.bpp=16;
    rpc_measure(&w,&p,61001);
    assert(!w.ms);
    rpc_field_phase=frame_edges=frame_ticks=0;
    rpc_advance(2000000);
    assert(frame_edges==60);
    puts("PASS: separate desktop windows and 60 Hz guest flyback at 800x600");
}

int main(void)
{
    video=calloc(1,2*MIB);
    main_ram=calloc(1,16*MIB);
    assert(video && main_ram);
    check_profile();
    for (unsigned bank=0;bank<2;++bank)
        indexed[bank][SVGA_WORDS]=rgb[bank][RGB_SVGA_WORDS]=GUARD;
    for (unsigned i=0;i<sizeof source;++i)
        source[i]=(uint8_t)(i*11+(i>>4)+(i>>17));
    for (unsigned i=0;i<256;++i)
        display.palette[i]=((i*71)&255) | (((i*97)&255)<<8) | (((i*139)&255)<<16);
    for (unsigned code=0;code<=6;++code) if (code!=5)
        for (unsigned layout=0;layout<3;++layout) {
            mode73(640,code,layout);
            mode73(800,code,layout);
        }
    puts("PASS: all pixels at 640x480 and 800x600, 1/2/4/8/16/32bpp, VRAM, mirror, DMA wrap and DRAM");
    pointer73(3);
    pointer73(4);
    pointer73(6);
    printf("RGB synthetic full frames=%u avg_us=%.1f peak_us=%llu\n",
           link73.rgb_full,link73.rgb_ticks/(2.0*link73.rgb_full),link73.rgb_peak/2);
    assert(link73.rgb_full);
    video_addr[1]-=16;
    tick73();
    assert(!link73.bpp && link73.transport==RGB_SVGA_MODE);
    for (unsigned i=0;i<RGB_SVGA_WORDS;++i) assert(!rgb[link73.sent&1][i]);
    video_addr[1]+=16;
    tick73();
    check_frame(800,32);
    link73.svga=link73.rgb_cap=0;
    display.writes++;
    tick73();
    assert(link73.scaled && link73.transport==VGA_MODE && link73.bpp==32);
    display.raw[0xe0]=0xe0001474;
    display.writes++;
    tick73();
    assert(link73.scaled && link73.transport==VGA_MODE && link73.bpp==8);
    puts("PASS: clipped cursor, idle and partial updates, invalid DMA blank and old RBF fallback");
    windows73();
    free(video);
    free(main_ram);
    return 0;
}
