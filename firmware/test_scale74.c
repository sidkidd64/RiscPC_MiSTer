// SPDX-License-Identifier: GPL-2.0-only
// Compile unchanged against v73 and v74. --bench times hdmi_update alone,
// with cached stand-in banks, excluding stimulus generation and the oracle.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>

enum { PIXELS74=320*480, BYTES74=PIXELS74*2, PAGES74=BYTES74/1024, CANARY74=0x5ca1ed };
static uint32_t status74[1024]={0,IB_ID,0xc000,SVGA_PROFILE_ID};
static uint32_t bank74[2][VGA_WORDS+1], rgb74[2][RGB_VGA_WORDS+1], oracle74[VGA_WORDS];
static struct hdmi_port link74={
    .status=status74, .svga=1, .rgb_cap=1,
    .vga={bank74[0],bank74[1]}, .rgb={rgb74[0],rgb74[1]}
};

static uint64_t publish74(void)
{
    struct hdmi_port *p=&link74;
    unsigned ack=p->sent;
    status74[0]=((p->tick+1)<<24)|ack;
    uint64_t ms=hdmi_ms(), t=rpc_now();
    hdmi_update(p,ms);
    uint64_t elapsed=rpc_now()-t;
    assert(p->sent && (!ack || ((p->sent^ack)&1)) && !p->detached);
    assert(status74[IB_HEADER]==(p->transport|p->sent));
    for (unsigned b=0;b<2;b++) {
        assert(bank74[b][VGA_WORDS]==CANARY74);
        assert(rgb74[b][RGB_VGA_WORDS]==CANARY74);
    }
    return elapsed;
}

static void check74(unsigned frames)
{
    // Keep v73's independent centre-sampled rasterizer as the oracle.
    assert(vidc_scaled(oracle74)==16);
    for (unsigned i=0;i<frames;i++) {
        publish74();
        assert(link74.transport==VGA_MODE && link74.bpp==16 && link74.scaled);
        assert(link74.width==320 && link74.height==480 && !link74.rgb_pixels);
        assert(!memcmp(bank74[link74.sent&1],oracle74,sizeof oracle74));
    }
}

static void mode74(uint32_t base, unsigned offset)
{
    display.bounds=15;
    display.raw[0x83]=128; display.raw[0x84]=448;
    display.raw[0x93]=33; display.raw[0x94]=513;
    display.raw[0xe0]=0xe000149c;
    display.writes++;
    video_ctrl=0x78;
    video_addr[1]=base+BYTES74-vidc_transfer(base);
    video_addr[2]=base;
    video_addr[3]=base+offset;
}

static void exercise74(void)
{
    mode74(VRAM,0);
    check74(2);
#ifdef RPC_SCALE74
    assert(link74.scale_full==1 && link74.scale_skip==1 && link74.scale_pixels==PIXELS74);
#endif
    // Each bank must receive the other bank's most recent dirty pages.
    for (unsigned i=0;i<24;i++) {
        unsigned off=((i*73)%PAGES74)*1024+(i&1 ? 1023 : 0);
        writememfb(VRAM+off,((uint8_t *)video)[off]^0xff);
        check74(1);
    }
    check74(1);
    uint64_t bytes=link74.bytes;
    memset(vram_dirty,1,PAGES74);
    vram_writes++;
    check74(2);
    writememfb(VRAM+BYTES74,0xff);
    check74(1);
    assert(link74.bytes==bytes);
#ifdef RPC_SCALE74
    assert(link74.scale_partial==24 && link74.scale_pixels==PIXELS74+24*512);
    assert(link74.scale_skip==5);
#endif
    display.palette[0]^=0xabcdef;
    display.palette[255]^=0xffffff;
    display.writes++;
    check74(2);
    // Negative origin, shape changes in main RAM, pen changes and removal.
    cursor.addr=RAM;
    display.raw[0x86]=127;
    display.raw[0x96]=32; display.raw[0x97]=43;
    display.raw[0x50]=0x500000ff;
    display.raw[0x60]=0x6000ff00;
    display.raw[0x70]=0x70ff0000;
    display.writes++;
    memset(main_ram,0xe4,88);
    check74(2);
    memset(main_ram,0x55,88);
    check74(1);
    display.raw[0x50]=0x50ffffff;
    display.writes++;
    check74(1);
    display.raw[0x86]=447;
    display.raw[0x96]=512; display.raw[0x97]=515;
    display.writes++;
    check74(2);
    cursor.addr=0;
    check74(2);
    mode74(VRAM+BYTES74,0);
    check74(1);
    mode74(VRAM+2*MIB,0);
    check74(2);
    mode74(VRAM+17,0);
    check74(2);
    writememfb(VRAM+17+BYTES74-1,0x55);
    check74(2);
    mode74(VRAM+2*MIB-32,BYTES74-16);
    check74(2);
    writememfb(VRAM,0xaa);
    check74(2);
    mode74(RAM+16*MIB-BYTES74,BYTES74-16);
    check74(2);
    ((uint8_t *)main_ram)[16*MIB-1]^=0xff;
    check74(2);
    video_addr[1]-=16;
    publish74();
    assert(!link74.bpp);
    for (unsigned i=0;i<VGA_WORDS;i++) assert(!bank74[link74.sent&1][i]);
    video_addr[1]+=16;
    check74(2);
    mode74(VRAM,0);
    check74(2);
    // Switch to the two native modes sharing the output bank or the LUT.
    display.raw[0x84]=768;
    display.raw[0xe0]=0xe0001474;
    display.writes++;
    publish74();
    assert(link74.bpp==8 && !link74.scaled && link74.transport==VGA_MODE);
    mode74(VRAM,0);
    check74(2);
    display.raw[0x84]=768;
    video_addr[1]+=BYTES74;
    display.writes++;
    publish74();
    assert(link74.bpp==16 && !link74.scaled && link74.transport==RGB_VGA_MODE);
    link74.rgb_cap=link74.svga=0;
    mode74(VRAM,0);
    check74(2);
    video_ctrl=0;
    publish74();
    assert(!link74.bpp);
    video_ctrl=0x78;
    check74(2);
    puts("PASS scale74 all 65536 colours, cursor, pens, both banks, dirty/idle, flips, "
         "DMA wrap, mirror, DRAM, blank, mode switches and old FPGA");
}

static void bench74(void)
{
    enum { FRAMES=100 };
    static const char *names[]={"full","sparse","same","palette"};
    mode74(VRAM,0);
    for (unsigned k=0;k<4;k++) {
        check74(2); // Settle both banks before counting writes for each load.
        uint64_t ticks=0, bytes=link74.bytes;
        uint32_t digest=0;
        for (unsigned f=0;f<FRAMES;f++) {
            if (k==0) {
                for (unsigned i=0;i<BYTES74/4;i++) video[i]^=0x9e3779b9u+f;
                memset(vram_dirty,1,PAGES74);
                vram_writes++;
            } else if (k==1) {
                for (unsigned j=0;j<8;j++) {
                    unsigned off=((f*13+j*31)%PAGES74)*1024;
                    video[off/4]^=0x5555aaaa;
                    vram_dirty[off/1024]=1;
                }
                vram_writes++;
            } else if (k==2) {
                memset(vram_dirty,1,PAGES74);
                vram_writes++;
            } else {
                display.palette[(f*29)&255]^=0xabcdef;
                display.writes++;
            }
            ticks+=publish74();
            uint32_t *frame=bank74[link74.sent&1];
            for (unsigned i=0;i<VGA_WORDS;i++) digest=digest*33u+frame[i];
            if (f%17==0 || f==FRAMES-1) {
                assert(vidc_scaled(oracle74)==16);
                assert(!memcmp(frame,oracle74,sizeof oracle74));
            }
        }
        printf("scale74 %s n=%u us/ticket=%.2f writes=%llu digest=%08x\n",
               names[k],FRAMES,ticks/(2.0*FRAMES),link74.bytes-bytes,digest);
    }
}

int main(int argc,char **argv)
{
    video=malloc(2*MIB);
    main_ram=malloc(16*MIB);
    assert(video && main_ram);
    for (unsigned i=0;i<2*MIB/4;i++) video[i]=i*2+(i*2+1u)*65536u;
    memcpy((uint8_t *)main_ram+16*MIB-BYTES74,video,BYTES74);
    for (unsigned i=0;i<256;i++)
        display.palette[i]=((i*71)&255) | (((i*97)&255)<<8) | (((i*139)&255)<<16);
    for (unsigned b=0;b<2;b++) bank74[b][VGA_WORDS]=rgb74[b][RGB_VGA_WORDS]=CANARY74;
    if (argc==2 && !strcmp(argv[1],"--bench")) bench74();
    else exercise74();
    free(video);
    free(main_ram);
    return 0;
}
