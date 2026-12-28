// SPDX-License-Identifier: GPL-2.0-only
// Build this file unchanged beside either the v88 or v89 firmware. The
// regular test is deterministic. --bench additionally times the publisher
// alone on a RAM-backed link. No timing threshold or hardware MIPS claim.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>

enum { WIDTH89=320, GUARD89=0x5ca1ed89, FRONT89=VRAM+0x10000, BACK89=VRAM+0x80000 };
enum trial89 { REPEAT89, PIXEL89, LINES89, FULL89, FLIP89, OVERLAY89, NCASE89 };
static const char *const names89[]={"identical","pixel","lines16","full","flip","overlay"};
static uint32_t status89[1024]={0,IB_ID,0xc000,0x5250434d};
static uint32_t bank89[2][VGA_WORDS+1], history89[2][VGA_WORDS], oracle89[VGA_WORDS];
static struct hdmi_port link89={
    .status=status89,.svga=1,.rgb_cap=1,.vidc16=1,
    .vga={bank89[0],bank89[1]}
};
static unsigned frames89, digest89=1, old_h89;

static unsigned long long clock89(void)
{
    struct timespec t;
    assert(clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&t)==0);
    return (unsigned long long)t.tv_sec*1000000000u+t.tv_nsec;
}

static void setup89(unsigned h)
{
    video_ctrl=0x78;
    display.bounds=15;
    display.raw[0x83]=128; display.raw[0x84]=128+WIDTH89;
    display.raw[0x93]=33;  display.raw[0x94]=33+h;
    display.raw[0xe0]=0xe000147c;
    video_addr[2]=video_addr[3]=FRONT89;
    video_addr[1]=BACK89+WIDTH89*h-vidc_transfer(FRONT89);
    cursor.addr=0;
    for (unsigned i=0;i<256;i++)
        display.palette[i]=((i*71)&255) | ((i*97&255)<<8) | ((i*139&255)<<16);
    ++display.writes;
    uint8_t *a=(uint8_t*)video+(FRONT89-VRAM);
    uint8_t *b=(uint8_t*)video+(BACK89-VRAM);
    for (unsigned i=0;i<WIDTH89*h;i++) {
        a[i]=(uint8_t)(i*13+(i>>6)+(i>>17)*43);
        b[i]=a[i]^0xbd;
    }
    memset(vram_dirty,1,sizeof vram_dirty);
    ++vram_writes;
}

static void update89(enum trial89 task,unsigned h,unsigned f)
{
    uint32_t *p=video+(FRONT89-VRAM)/4;
    unsigned count=WIDTH89*h;
    switch (task) {
    case FULL89:
        // Every pixel changes, including low-byte carry into adjacent pixels.
        for (unsigned i=0;i<count/4;i++) p[i]+=0x01010101u;
        /* fall through */
    case REPEAT89:
        // Model a complete rewrite even when the data stays identical.
        memset(vram_dirty+((FRONT89-VRAM)>>10),1,(count+1023)>>10);
        ++vram_writes;
        break;
    case PIXEL89:
    case LINES89:
        for (unsigned i=0;i<(task==PIXEL89?1u:16u);i++) {
            unsigned off=WIDTH89*((f*43u+i*h/16)%h)+(f*233u+i*7)%WIDTH89;
            writememfb(FRONT89+off,((uint8_t*)p)[off]^0x83);
        }
        break;
    case FLIP89:
        // Stable A and B pages, switched solely by the VIDINIT register.
        video_addr[3]=(f&1)?FRONT89:BACK89;
        break;
    case OVERLAY89:
        if ((f&7)==7) {
            cursor.addr=0;
        } else if (f&1) {
            // Change the cursor shape without touching the video registers.
            memset(main_ram,0xaa,8*16);
        } else {
            cursor.addr=RAM;
            memset(main_ram,0x55,8*16);
            display.raw[0x50]=display.palette[53];
            display.raw[0x60]=display.palette[119];
            display.raw[0x86]=128-21+(f*59u)%360;
            display.raw[0x96]=33-10+(f*37u)%(h+15);
            display.raw[0x97]=display.raw[0x96]+16;
            display.palette[(f*29u)&255]^=0x3fc84d;
            ++display.writes;
        }
        break;
    default: abort();
    }
}

static void tick89(unsigned h)
{
    struct hdmi_port *p=&link89;
    unsigned ack=p->sent, old_changes=p->changed88, old_delta=p->delta88;
    assert(vidc_scaled(oracle89)==8);
    int change=!ack || h!=old_h89 || memcmp(history89[ack&1],oracle89,sizeof oracle89);
    status89[0]=((p->tick+1)<<24)|ack;
    hdmi_update(p,hdmi_ms());
    assert(!p->detached && p->sent && (!ack || ((p->sent^ack)&1)));
    assert(p->transport==VGA_MODE && p->width==WIDTH89 && p->height==h && p->bpp==8);
    assert(status89[IB_HEADER]==(VGA_MODE|p->sent));
    assert(p->delta88==(unsigned)change && p->changed88==old_changes+old_delta);
    old_h89=h;
    ++frames89;
    unsigned bank=p->sent&1;
    memcpy(history89[bank],oracle89,sizeof oracle89);
    for (unsigned k=0;k<2;k++) {
        assert(bank89[k][VGA_WORDS]==GUARD89);
        if (!memcmp(history89[k],bank89[k],sizeof oracle89)) continue;
        for (unsigned j=0;j<VGA_WORDS;j++)
            if (bank89[k][j]!=history89[k][j])
                fatal("Raster89 frame=%u bank=%u word=%u got=%08x want=%08x\n",
                      frames89,k,j,bank89[k][j],history89[k][j]);
    }
    // Both complete surfaces were checked above. A small independent digest
    // of the active bank makes automatic cross-build comparisons easy.
    for (unsigned j=0;j<VGA_WORDS;j+=37) digest89=digest89*31u+bank89[bank][j];
    digest89=digest89*31u+p->delta88;
}

static void timed89(enum trial89 task,unsigned h)
{
    enum { WARM=16, RUN=512 };
    setup89(h);
    unsigned long long elapsed=0,bytes=0;
    uint32_t digest=1;
    for (unsigned f=0;f<WARM+RUN;f++) {
        update89(task,h,f);
        status89[0]=((link89.tick+1)<<24)|link89.sent;
        if (f==WARM) bytes=link89.bytes;
        unsigned long long now=hdmi_ms();
        unsigned long long t=clock89();
        hdmi_update(&link89,now);
        unsigned long long dt=clock89()-t;
        if (f>=WARM) elapsed+=dt;
        assert(link89.sent && !link89.detached);
        unsigned bank=link89.sent&1;
        digest=digest*31u+bank89[bank][(f*4831u)%VGA_WORDS];
        // Verify both final tickets without a full reference scan or large
        // cache-polluting reads between the other timed publications.
        if (f>=WARM+RUN-2) {
            assert(vidc_scaled(oracle89)==8);
            assert(!memcmp(bank89[bank],oracle89,sizeof oracle89));
        }
    }
    printf("Raster89 mode=320x%u case=%s frames=%u ns=%llu bytes=%llu digest=%08x\n",
           h,names89[task],RUN,elapsed/RUN,link89.bytes-bytes,digest);
}

int main(int argc,char **argv)
{
    if (argc>2 || (argc==2 && strcmp(argv[1],"--bench"))) return 2;
    video=calloc(1,2*MIB);
    main_ram=calloc(1,MIB);
    assert(video && main_ram);
    bank89[0][VGA_WORDS]=bank89[1][VGA_WORDS]=GUARD89;
    // Force 24-bit ticket rollover in addition to the 8-bit tick wraps.
    status89[IB_HEADER]=VGA_MODE|(IB_MASK-13);
    const unsigned heights[]={200,256};
    for (unsigned i=0;i<2;i++) for (unsigned j=0;j<NCASE89;j++) {
        unsigned h=heights[i];
        setup89(h);
        tick89(h);
        tick89(h);
        unsigned long long bytes=link89.bytes;
        for (unsigned f=0;f<32;f++) {
            update89(j,h,f);
            tick89(h);
        }
        printf("Check89 mode=320x%u case=%s frames=32 bytes=%llu\n",
               h,names89[j],link89.bytes-bytes);
    }
    assert(link89.acknowledgements+1==frames89 && link89.ack88+1==frames89);
    printf("PASS: Raster89 %u frames, scalar pixels, cursor, palette, both banks, ACK changes digest=%08x\n",
           frames89,digest89);
    if (argc==2)
        for (unsigned i=0;i<2;i++) for (unsigned j=0;j<NCASE89;j++) timed89(j,heights[i]);
    free(video); free(main_ram);
    return 0;
}
