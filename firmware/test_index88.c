// SPDX-License-Identifier: GPL-2.0-only
// Exercise the real alternating HDMI publisher. The full scalar scaler
// supplies the expected 640x480 indices and all 256 palette entries.
// Keep a separate history for each acknowledged DDR surface.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>

enum { SENTINEL88=0x5ca1ed88, FIRST88=VRAM+0x10000, SECOND88=VRAM+0x90000 };
static uint32_t status88[1024]={0,IB_ID,0xc080,0x52504344};
static uint32_t surface88[2][VGA_WORDS+1], history88[2][VGA_WORDS], expected88[VGA_WORDS];
static struct hdmi_port link88={
    .status=status88, .svga=1, .rgb_cap=1, .vidc16=1,
    .vga={surface88[0],surface88[1]}
};
static unsigned frames88,seen88[2];

static void tick88(void)
{
    struct hdmi_port *p=&link88;
    unsigned ack=p->sent;
    assert(vidc_scaled(expected88)==8);
    status88[0]=((p->tick+1)<<24)|ack;
    hdmi_update(p,hdmi_ms());
    assert(!p->detached && p->sent && (!ack || ((p->sent^ack)&1)));
    assert(p->transport==VGA_MODE && p->bpp==8);
    assert(status88[IB_HEADER]==(VGA_MODE|p->sent));
    unsigned bank=p->sent&1;
    memcpy(history88[bank],expected88,sizeof expected88);
    ++frames88;
    ++seen88[bank];
    for (unsigned k=0;k<2;k++) {
        assert(surface88[k][VGA_WORDS]==SENTINEL88);
        if (!memcmp(history88[k],surface88[k],sizeof expected88)) continue;
        for (unsigned i=0;i<VGA_WORDS;i++) if (history88[k][i]!=surface88[k][i])
            fatal("Index88 frame=%u active=%u bank=%u word=%u got=%08x want=%08x\n",
                  frames88,bank,k,i,surface88[k][i],history88[k][i]);
    }
}

static void pair88(void)
{
    tick88();
    tick88();
    assert(!memcmp(surface88[0],surface88[1],sizeof expected88));
}

static void mode88(unsigned width,unsigned height,uint32_t base)
{
    display.bounds=15;
    display.raw[0x83]=128;
    display.raw[0x84]=128+width;
    display.raw[0x93]=33;
    display.raw[0x94]=33+height;
    display.raw[0xe0]=0xe0001478;
    ++display.writes;
    video_ctrl=0x78;
    video_addr[2]=video_addr[3]=base;
    video_addr[1]=base+width*height-vidc_transfer(base);
}

static void patch88(uint32_t addr,unsigned bit)
{
    unsigned offset=(addr-VRAM)&(2*MIB-1);
    writememfb(addr,((uint8_t*)video)[offset]^bit);
}

static void trial88(unsigned h,unsigned offset)
{
    unsigned bytes=320*h, a=FIRST88+offset, b=SECOND88+offset;
    mode88(320,h,a);
    pair88();
    assert(link88.scaled && link88.width==320 && link88.height==h);
    // Consecutive changes leave different pages outstanding on each bank.
    patch88(a,0x41); tick88();
    patch88(a+bytes-1,0x82); tick88();
    patch88(a+319,1); patch88(a+320,2); tick88();
    patch88(FIRST88+1023,4); patch88(FIRST88+1024,8); pair88();
    patch88(a+bytes/2,0); pair88(); // dirty but unchanged
    for (unsigned i=0;i<18;i++) {
        patch88(a+(i*17489u+421u)%bytes,1u<<(i%8));
        tick88();
    }
    pair88();
    display.palette[0]^=0x1a69bf;
    display.palette[255]^=0x3fc84d;
    ++display.writes;
    tick88();
    patch88(a+960,3); pair88();
    // Draw to the hidden source between successive base-only flips.
    video_addr[1]=b+bytes-2048;
    patch88(b+9,0xc7); pair88();
    video_addr[3]=b; tick88();
    patch88(a+47,0x55);
    video_addr[3]=a; tick88();
    video_addr[3]=b; pair88();
    video_addr[3]=a; pair88();

    // Enable the cursor, change its shape in RAM without a VIDC
    // write, clip the opposite edge, then remove it on a clean frame.
    cursor.addr=RAM;
    memset(main_ram,0x55,32);
    display.raw[0x50]=display.palette[53];
    display.raw[0x60]=display.palette[119];
    display.raw[0x86]=128-21;
    display.raw[0x96]=33-1;
    display.raw[0x97]=33+3;
    ++display.writes;
    assert(cursor_view().shape);
    tick88();
    memset(main_ram,0xaa,32); pair88();
    display.raw[0x86]=128+314;
    display.raw[0x96]=33+h-2;
    display.raw[0x97]=33+h+2;
    ++display.writes;
    tick88();
    cursor.addr=0; pair88();
    patch88(a+13,0xf2); pair88();

    // Wrap within one row, cross the 2 MiB VRAM mirror, and return
    // to linear scanout without manufacturing any new dirty marks.
    mode88(320,h,a);
    video_addr[3]=a+bytes-16; pair88();
    patch88(a+9,0xc1); pair88();
    mode88(320,h,VRAM+2*MIB-32); pair88();
    patch88(VRAM+5,0x21); tick88();
    mode88(320,h,a+2*MIB); pair88();
    mode88(640,480,FIRST88); tick88();
    assert(!link88.scaled);
    mode88(320,h,a); pair88();
    mode88(320,h==200 ? 256 : 200,a); tick88();
    mode88(320,h,a); pair88();
}

int main(void)
{
    video=calloc(1,2*MIB);
    main_ram=calloc(1,16*MIB);
    assert(video && main_ram);
    for (unsigned i=0;i<2;i++) surface88[i][VGA_WORDS]=SENTINEL88;
    for (unsigned i=0;i<256;i++)
        display.palette[i]=((i*71)&255) | (((i*97)&255)<<8) | (((i*139)&255)<<16);
    for (unsigned i=0;i<2*MIB;i++)
        ((uint8_t*)video)[i]=(uint8_t)(i*13+(i>>6)+(i>>17)*43);
    memset(vram_dirty,1,sizeof vram_dirty);
    ++vram_writes;
    trial88(200,0);
    trial88(256,0);
    trial88(200,1008);
    trial88(256,16);
    // Include a tick rollover, both source height limits and a DRAM
    // display whose stores do not set any VRAM dirty bits.
    mode88(320,96,FIRST88); pair88();
    mode88(320,480,FIRST88); pair88();
    mode88(320,256,RAM+0x10000); pair88();
    main_ram[0x10000/4+100]^=0x9a736532; pair88();
    mode88(320,256,FIRST88); pair88();
    assert(link88.indexed88 && link88.ack88 && link88.changed88<link88.ack88);
    unsigned rows=link88.rows88, scans=link88.scans88, changes=link88.changed88;
    unsigned src=video_addr[3]&0x1fffffffu;
    for (unsigned i=0;i<100;i++) {
        patch88(src+320*i,1);
        pair88();
        patch88(src+320*i,0);
        pair88();
    }
    printf("Index88 one-pixel and identical writes: scans=%u source_rows=%u changes=%u\n",
           link88.scans88-scans,link88.rows88-rows,link88.changed88-changes);
    assert(link88.rows88-rows==100 && link88.changed88-changes==100);
    assert(seen88[0] && seen88[1] && link88.acknowledgements+1==frames88);
    printf("PASS: Index88 %u frames, 320x200/256 C256, both DDR banks, dirty, palette, cursor, flips and wrap\n",frames88);
    free(main_ram);
    free(video);
    return 0;
}
