// SPDX-License-Identifier: GPL-2.0-only
// Test the transmitted words AND final colour independently of the link.
// --fixture writes two real DDR slot images for the SystemVerilog test.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>

enum { N=320*480, BYTES=N*2, PAGES=BYTES/1024, SIZE=(BYTES+5120)/4 };
_Static_assert(SIZE==(int)VIDC16_WORDS && SIZE==78080,"raw VGA wire size");
static uint32_t status[1024]={0,IB_ID,0xc080,SVGA_PROFILE_ID,[IB_HEADER]=VIDC16_MODE|(IB_MASK-1)};
static uint32_t slot[2][SIZE+1], visible[N], previous[N];
static struct hdmi_port link76={.status=status,.svga=1,.rgb_cap=1,.vidc16=1,.vga={slot[0],slot[1]}};
static uint64_t now;
static int valid;

static void mode(uint32_t base,unsigned offset)
{
    display.bounds=15;
    display.raw[0x83]=128; display.raw[0x84]=448;
    display.raw[0x93]=33; display.raw[0x94]=513;
    display.raw[0xe0]=0xe000149c;
    display.writes++;
    video_ctrl=0x78;
    video_addr[1]=base+BYTES-vidc_transfer(base);
    video_addr[2]=base; video_addr[3]=base+offset;
}

static void pattern(unsigned k)
{
    for (unsigned i=0;i<2*MIB/4;i++) {
        unsigned a=2*i+k*119;
        video[i]=(a&65535) | ((a+1)<<16);
    }
    vram_writes++;
    memset(vram_dirty,1,PAGES);
    for (unsigned i=0;i<256;i++)
        display.palette[i]=((i*71+k*45)&255) | (((i*97+k*3)&255)<<8) | (((i*139+k*177)&255)<<16);
    display.writes++;
}

static void pointer(int x,int y,int h)
{
    display.raw[0x86]=128+x;
    display.raw[0x96]=33+y; display.raw[0x97]=33+y+h;
    display.raw[0x50]=0x50112233;
    display.raw[0x60]=0x60667788;
    display.raw[0x70]=0x70abcdef;
    cursor.addr=RAM;
    for (unsigned i=0;i<2*h;i++) main_ram[i]=0x1be4c693u^(0x0f0f0f0fu*i);
    display.writes++;
}

static uint64_t publish(void)
{
    struct hdmi_port *p=&link76;
    unsigned old=p->accepted;
    status[0]=((p->tick+1)<<24)|old;
    uint64_t t=rpc_now();
    hdmi_update(p,now);
    uint64_t elapsed=rpc_now()-t;
    assert(!p->detached && p->sent && (!old || ((old^p->sent)&1)));
    assert(p->accepted==old && status[IB_HEADER]==(p->transport|p->sent));
    for (unsigned i=0;i<2;i++) assert(slot[i][SIZE]==0x73616665);
    return elapsed;
}
static void ack(void)
{
    now+=17;
    status[0]=(link76.tick<<24)|link76.sent;
    hdmi_update(&link76,now);
    assert(link76.accepted==link76.sent);
}

// Oracle 1: sample guest DMA one byte at a time, use the pre-existing
// truecolour CPU renderer and composite the guest pointer onto 320 pixels.
// Oracle 2: independently decode the actual bytes submitted for scanout.
static void oracle(const uint32_t *frame)
{
    static uint8_t bytes[BYTES];
    struct vidc_lut lut;
    vidc_lut_init(&lut);
    uint32_t a=video_addr[3];
    for (unsigned i=0;i<BYTES;i++) {
        bytes[i]=vidc_dram(a) ? ((uint8_t*)main_ram)[a-RAM] :
                               ((uint8_t*)video)[(a-VRAM)%(2*MIB)];
        if (++a==vidc_end(video_addr[3])) a=video_addr[2];
    }
    assert(!memcmp(frame,bytes,BYTES));
    vidc_truecolour(visible,bytes,N,16,&lut);
    vidc_pointer(visible,cursor_view(),320,480,NULL,1);
    const uint32_t *pal=frame+N/2;
    const uint8_t *rows=(const uint8_t *)(pal+320);
    int left=(int)pal[256];
    for (unsigned i=0;i<256;i++) assert(pal[i]==(display.palette[i]&0xffffff));
    for (unsigned i=260;i<320;i++) assert(!pal[i]);
    for (int i=0;i<N;i++) {
        unsigned v=(frame[i/2]>>((i&1)*16))&65535;
        unsigned colour=((pal[v%256]&255)<<16) | (pal[v/16%256]&0xff00) | (pal[v/256]>>16);
        int dx=i%320-left;
        if (dx>=0 && dx<32) {
            unsigned pen=rows[i/320*8+dx/4]>>(2*(dx%4))&3;
            if (pen) colour=pal[256+pen];
        }
        assert(visible[i]==colour);
    }
}

static enum hdmi_delta check(void)
{
    struct hdmi_motion before=link76.motion;
    publish();
    assert(link76.bpp==16 && link76.scaled && link76.transport==0x56000000);
    oracle(slot[link76.sent&1]);
    enum hdmi_delta d=!valid ? HDMI_FIRST :
        memcmp(previous,visible,sizeof visible) ? HDMI_CHANGED : HDMI_REPEAT;
    assert(link76.delta==d);
    assert(!memcmp(&before,&link76.motion,sizeof before));
    memcpy(previous,visible,sizeof previous);
    valid=1;
    ack();
    assert(link76.motion.first==before.first+(d==HDMI_FIRST));
    assert(link76.motion.changed==before.changed+(d==HDMI_CHANGED));
    assert(link76.motion.repeat==before.repeat+(d==HDMI_REPEAT));
    return d;
}

static void fixture(const char *path)
{
    FILE *f=fopen(path,"wb");
    assert(f);
    for (unsigned i=0;i<2;i++) {
        mode(VRAM,0);
        pattern(i);
        pointer(i ? 303 : -7,i ? 391 : -3,104);
        check();
        const uint32_t *a=slot[link76.sent&1];
        assert(fwrite(a,4,SIZE,f)==SIZE);
    }
    assert(!fclose(f));
    puts("PASS: 624640 bytes, different pixels, palettes and clipped pointers");
}

static uint64_t timed_publish(void)
{
    struct hdmi_port *p=&link76;
    unsigned old=p->sent;
    status[0]=((p->tick+1)<<24)|old;
    uint64_t ms=hdmi_ms(),t=rpc_now();
    hdmi_update(p,ms);
    uint64_t elapsed=rpc_now()-t;
    assert(p->sent && (!old || ((old^p->sent)&1)) && !p->detached);
    assert(status[IB_HEADER]==(VIDC16_MODE|p->sent));
    for (unsigned i=0;i<2;i++) assert(slot[i][SIZE]==0x73616665);
    return elapsed;
}

// Same stimulus and timed section as test_scale74. Compare time and DDR
// volume, never digest values across the two different formats.
static void bench(void)
{
    mode(VRAM,0);
    pattern(0);
    for (unsigned i=0;i<2*MIB/4;i++) video[i]=i*2+(i*2+1u)*65536u;
    enum { FRAMES=100 };
    static const char *names[]={"full","sparse","same","palette"};
    for (unsigned k=0;k<4;k++) {
        timed_publish(); timed_publish();
        oracle(slot[link76.sent&1]);
        uint64_t ticks=0;
        unsigned long long bytes=link76.bytes;
        uint32_t digest=0;
        for (unsigned f=0;f<FRAMES;f++) {
            if (k==0) {
                for (unsigned i=0;i<BYTES/4;i++) video[i]^=0x9e3779b9u+f;
                memset(vram_dirty,1,PAGES);
                vram_writes++;
            } else if (k==1) {
                for (unsigned j=0;j<8;j++) {
                    unsigned off=((f*13+j*31)%PAGES)*1024;
                    video[off/4]^=0x5555aaaa;
                    vram_dirty[off/1024]=1;
                }
                vram_writes++;
            } else if (k==2) {
                memset(vram_dirty,1,PAGES);
                vram_writes++;
            } else {
                display.palette[(f*29)&255]^=0xabcdef;
                display.writes++;
            }
            ticks+=timed_publish();
            uint32_t *frame=slot[link76.sent&1];
            for (unsigned i=0;i<SIZE;i++) digest=digest*33u+frame[i];
            if (f%17==0 || f==FRAMES-1) oracle(frame);
        }
        printf("vidc76 %s n=%u us/ticket=%.2f writes=%llu digest=%08x\n",
               names[k],FRAMES,ticks/(2.0*FRAMES),link76.bytes-bytes,digest);
    }
}

static void exercise(void)
{
    unsetenv("RISCPC_RGB332");
    assert(hdmi_caps(status,255)==0xc080 && !hdmi_caps(status,0));
    assert(hdmi_vidc16_enabled(hdmi_caps(status,255)));
    setenv("RISCPC_RGB332","1",1);
    assert(!hdmi_vidc16_enabled(hdmi_caps(status,255)));
    unsetenv("RISCPC_RGB332");
    status[2]=0xc000;
    assert(!hdmi_vidc16_enabled(hdmi_caps(status,255)));
    status[2]=0x8080;
    assert(!hdmi_vidc16_enabled(hdmi_caps(status,255)));
    status[2]=0xc080;
    mode(VRAM,0);
    for (unsigned i=0;i<256;i++) display.palette[i]=i*0x010101u;
    assert(check()==HDMI_FIRST && link76.sent==IB_MASK);
    assert(check()==HDMI_REPEAT && link76.sent==2);
    writememfb(VRAM,1);
    assert(check()==HDMI_CHANGED); // lowest red bit now visible
    uint64_t before=link76.bytes;
    writememfb(VRAM,0);
    assert(check()==HDMI_CHANGED && before==link76.bytes); // slot already up to date
    display.palette[1]&=0xffff00; display.writes++;
    assert(check()==HDMI_REPEAT); // unused pen
    writememfb(VRAM,1);
    assert(check()==HDMI_REPEAT); // same visible colour
    display.palette[1]^=1; display.writes++;
    assert(check()==HDMI_CHANGED);
    assert(check()==HDMI_REPEAT);
    pointer(0,0,32); main_ram[0]=1;
    assert(check()==HDMI_CHANGED);
    writememfb(VRAM,2);
    assert(check()==HDMI_REPEAT); // opaque cursor
    main_ram[0]=2;
    assert(check()==HDMI_CHANGED); // RAM-only pointer edit
    display.raw[0x60]^=1; display.writes++;
    assert(check()==HDMI_CHANGED);
    pointer(-31,-31,512); check();
    pointer(-32,0,32); check();
    pointer(319,479,32); main_ram[0]=3; check();
    pointer(320,480,32); check();
    cursor.addr=0; check();

    pattern(0); check(); check(); // all 65536 input codes
    mode(VRAM+2*MIB,0); assert(check()==HDMI_REPEAT);
    mode(VRAM+11,0); check(); check();
    mode(VRAM+2*MIB-32,BYTES-16); check(); check();
    mode(RAM+16*MIB-BYTES,BYTES-16); check(); check();
    ((uint8_t*)main_ram)[16*MIB-1]=88;
    assert(check()==HDMI_CHANGED);
    video_addr[1]-=16;
    publish(); assert(!link76.bpp); ack();
    for (unsigned i=0;i<SIZE;i++) assert(!slot[link76.sent&1][i]);
    valid=0;
    mode(VRAM,0);
    assert(check()==HDMI_FIRST);
    display.raw[0x84]=768; display.raw[0xe0]=0xe0001474; display.writes++;
    publish(); assert(link76.transport==VGA_MODE && link76.bpp==8); ack();
    valid=0;
    mode(VRAM,0);
    assert(check()==HDMI_FIRST);
    link76.vidc16=0; display.writes++;
    publish(); assert(link76.transport==VGA_MODE && link76.bpp==16); ack();
    assert(vidc_scaled(visible)==16 && !memcmp(visible,slot[link76.sent&1],VGA_WORDS*4));
    valid=0;
    link76.vidc16=1; display.writes++;
    assert(check()==HDMI_FIRST);
    unsigned seed=123123;
    for (unsigned i=0;i<200;i++) {
        seed=1664525u*seed+1013904223u;
        if (!(i%13)) pointer((int)(seed%390)-35,seed%477,32);
        else if (!(i%7)) { display.palette[seed&255]^=seed; display.writes++; }
        else writememfb(VRAM+(seed%BYTES),seed>>24);
        check();
    }
    puts("PASS: VIDC16 command, 65536 colours, cursor, motion, both banks, ACK wrap, DMA wrap, DRAM, blank, fallback and 200 mixed frames");
}

int main(int argc,char **argv)
{
    video=calloc(1,2*MIB);
    main_ram=calloc(1,16*MIB);
    assert(video && main_ram);
    slot[0][SIZE]=slot[1][SIZE]=0x73616665;
    if (argc==3 && !strcmp(argv[1],"--fixture")) fixture(argv[2]);
    else if (argc==2 && !strcmp(argv[1],"--bench")) bench();
    else exercise();
    free(video);
    free(main_ram);
    return 0;
}
