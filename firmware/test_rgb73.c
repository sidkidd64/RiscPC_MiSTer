// SPDX-License-Identifier: GPL-2.0-only
// Write the actual HPS scanout to the DDR fixtures consumed by test_svga.sv.
// Model two acknowledged frames with different geometry, parity and colour.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>

static uint32_t rgb73[2][RGB_SVGA_WORDS], indexed73[2][SVGA_WORDS];
static uint32_t mailbox[1024]={0x01000004,IB_ID,0x0100c000,SVGA_PROFILE_ID};

int main(void)
{
    struct hdmi_port p={.svga=1,.rgb_cap=1,.status=mailbox,
        .rgb={rgb73[0],rgb73[1]},.vga={indexed73[0],indexed73[1]}};
    main_ram=calloc(1,128*MIB);
    video=calloc(1,2*MIB);
    assert(main_ram && video);
    display.bounds=15;
    display.raw[0xe0]=0xe00014d8;
    video_ctrl=0x78;
    video_addr[2]=video_addr[3]=VRAM;
    cursor.addr=0;
    for (unsigned i=0;i<256;++i) display.palette[i]=i*0x010101u;
    mailbox[IB_HEADER]=VGA_MODE|4u;
    for (unsigned f=0;f<2;++f) {
        unsigned w=f ? 640:800, h=f ? 480:600;
        display.raw[0x84]=w;
        display.raw[0x94]=h;
        video_addr[1]=VRAM+w*h*4-2048;
        ++display.writes;
        for (unsigned i=0;i<w*h;++i) {
            uint8_t r=(i>>11)^0x97, g=(i>>5)^0xa3, b=i^0x5d;
            ((uint32_t *)video)[i]=r | g<<8 | b<<16 | 0xad000000u;
        }
        hdmi_update(&p,(f+1)*16);
        assert(!p.detached && !p.scaled && p.bpp==32 && p.width==w && p.height==h);
        assert(mailbox[IB_HEADER]==(f ? 0x54000006u:0x55000005u));
        const uint32_t *frame=rgb73[p.sent&1];
        for (unsigned i=0;i<w*h;++i) {
            uint32_t expected=(((i>>11)^0x97)&255)<<16 |
                              (((i>>5)^0xa3)&255)<<8 | ((i^0x5d)&255);
            assert(frame[i]==expected);
        }
        FILE *file=fopen(f ? "frame.640":"frame.800","wb");
        assert(file && fwrite(frame,4,w*h,file)==w*h && !fclose(file));
        mailbox[0]=0x02000000u|p.sent;
    }
    free(main_ram);
    free(video);
    puts("PASS: 787200 RGBx guest pixels to 0x55 and 0x54 direct DDR frames");
}
