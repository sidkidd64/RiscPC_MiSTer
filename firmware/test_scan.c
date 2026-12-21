// SPDX-License-Identifier: GPL-2.0-only
// Differential test of dirty page publication. No MMIO or physical DDR.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>

static uint32_t banks[2][VGA_WORDS], out[VGA_WORDS], ref[VGA_WORDS];
static unsigned seed = 0x4811c08u;
static unsigned mix(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static void setup(void)
{
    display.bounds = 15;
    display.raw[0x83] = 128;
    display.raw[0x84] = 768;
    display.raw[0x93] = 33;
    display.raw[0x94] = 513;
    display.raw[0xe0] = 0xe0001474;
    video_ctrl = 0x78;
    video_addr[2] = video_addr[3] = VRAM;
    video_addr[1] = VRAM + 640*480 - 2048;
    cursor.addr = RAM;
    for (unsigned i=0; i<256; ++i) display.palette[i] = mix() & 0x00ffffff;
    for (unsigned i=0; i<1024; ++i) main_ram[i] = mix();
}

static void draw_cursor_test(unsigned n)
{
    display.raw[0x86] = 110 + n%690;
    display.raw[0x96] = 21 + n%500;
    display.raw[0x97] = display.raw[0x96] + 24;
    main_ram[n % 48] ^= 0x17224386;
}

static void compare(void)
{
    struct hdmi_port p = { .vga = { banks[0], banks[1] } };
    setup();
    for (unsigned i=0; i<1024; ++i) {
        if (i%32 == 0) {
            // Change the DMA base, mirror, alignment, ring length or bpp.
            setup();
            switch (i/32 % 8) {
            case 1: video_addr[3] += 1024; video_addr[1] += 1024; break;
            case 2: video_addr[3] += 640; video_addr[1] += 640; break;
            case 3: video_addr[3] += 2*MIB-3072; video_addr[1] += 2*MIB-3072; break;
            case 4: video_addr[3] += 4096; break;
            case 5: display.raw[0xe0] -= 0x20; break;
            case 6: video_addr[3] += 6*MIB; video_addr[1] += 6*MIB; break;
            }
        }
        if (i%7 == 0) { // palette only
            display.palette[mix()%256] = mix() & 0xffffff;
        } else if (i%7 == 1) { // redraw pens with no movement
            display.raw[0x50 + 16*(mix()%3)] = mix() & 0xffffff;
        } else if (i%7 == 2) { // same coordinates, different shape
            main_ram[0] = mix();
        } else if (i%7 == 3) {
            cursor.addr = 0;
        } else {
            cursor.addr = RAM;
            draw_cursor_test(mix());
            for (unsigned j=0; j<32; ++j) {
                unsigned addr = video_addr[3] + mix()%(640*480);
                if (j&1) writememfb(addr, mix());
                else writememfl(addr, mix());
            }
        }
        int depth = hdmi_vga(&p,out,cursor_view());
        assert(depth > 0 && depth == vidc_vga(ref));
        assert(!memcmp(ref,out,sizeof ref));
        assert(!!p.direct == ((i/32%8 <= 1) || (i/32%8 >= 6)));
        // Feed slots in unpredictable order to keep old changes outstanding.
        unsigned bank = mix() & 1;
        hdmi_copy(&p,bank,out,VGA_WORDS);
        assert(!memcmp(ref,banks[bank],sizeof ref));
    }
    puts("PASS: 1024 native, mirrored, wrapped and lower-depth frames, both banks, palette and cursor");
}

static uint8_t *scan_tick(struct hdmi_port *p)
{
    p->status[0] = ((p->tick+1) << 24) | p->sent;
    uint32_t prev = p->sent;
    hdmi_update(p,(p->tick+1)*16);
    assert(p->sent && p->sent != prev && !p->detached);
    assert(p->status[IB_HEADER] == (p->transport | p->sent));
    return (uint8_t *)banks[p->sent & 1];
}

static void modes(void)
{
    uint32_t status[1024] = {0,IB_ID};
    static uint32_t packed[2][IB_WORDS];
    struct hdmi_port p = { .status = status, .vga = { banks[0], banks[1] },
                           .slot = { packed[0], packed[1] } };
    setup();
    cursor.addr = 0;
    for (unsigned i=0; i<256; ++i) display.palette[i] = i * 0x010101u;
    assert(vidc_vga(ref) == 8);
    assert(!memcmp(scan_tick(&p),ref,sizeof ref) && p.direct);
    assert(!memcmp(scan_tick(&p),ref,sizeof ref) && p.direct);

    // Low-res video. Flip through all depths while the FPGA keeps ticking.
    // The scan starts in the last eight bytes of a one-bank VRAM window.
    display.raw[0x84] = 128+320;
    display.raw[0x94] = 33+240;
    video_ctrl = 0x74;
    video_addr[1] = 512*1024-1024; // only the low 24 bits participate
    io_access(0x032001dc,1,0x40000000u | (VRAM+512*1024-8));
    assert(video_addr[3] == (0x40000000u | (VRAM+512*1024-8)));
    uint8_t *v = (uint8_t *)video;
    for (unsigned f=0; f<6; ++f) {
        display.raw[0xe0] = 0xe0001414 | (f << 5);
        ++display.writes;
        unsigned depth = 1u << f;
        unsigned bytes = 320*240*depth/8;
        memset(v,0,bytes);
        memset(v+512*1024-8,0xff,8);
        v[bytes-9] = 0xff;
        uint8_t *pixels = scan_tick(&p);
        assert(!p.direct && p.transport == VGA_MODE && p.bpp == depth && p.scaled);
        unsigned white = depth < 8 ? (1u<<depth)-1 : 255;
        assert(pixels[0] == white && pixels[128/depth-1] == white);
        assert(!pixels[128/depth] && !memcmp(pixels,pixels+640,640));
        assert(pixels[640*480-1] == (depth == 32 ? 0 : depth == 16 ? 31 : white));
    }

    // DRAM in the last SIMM window. Exercise wrap inside a line and
    // writes to ordinary RAM without any VRAM or register activity.
    display.raw[0xe0] = 0xe0001474;
    video_ctrl = 0x20;
    uint32_t last = RAM + 128*MIB;
    video_addr[1] = last - 16;
    video_addr[2] = last - 320*240;
    io_access(0x032001dc,1,last-8);
    assert(video_addr[3] == last-16);
    uint8_t *r = (uint8_t *)main_ram + 128*MIB;
    r[-16] = 73; r[-1] = 74; r[-320*240] = 75;
    uint8_t *pixels = scan_tick(&p);
    assert(p.bpp == 8 && pixels[0] == 73 && pixels[31] == 74 && pixels[32] == 75);
    r[-16] = 76;
    assert(scan_tick(&p)[0] == 76 && scan_tick(&p)[0] == 76);

    // An invalid wrap must blank without reading an unmapped source.
    video_addr[2] = RAM;
    pixels = scan_tick(&p);
    assert(!p.bpp && !pixels[0] && !pixels[31] && !pixels[32]);
    video_addr[3] = last;
    scan_tick(&p);
    assert(!p.bpp);
    setup();
    display.raw[0x94] = 33+256;
    display.raw[0xe0] = 0xe0001414;
    cursor.addr = 0;
    scan_tick(&p);
    assert(p.transport == IB_MODE && !p.direct && p.bpp == 1);
    assert(vidc_frame(ref) == 1 && !memcmp(packed[p.sent & 1],ref,IB_WORDS*4));
    setup();
    assert(vidc_vga(ref) == 8);
    assert(!memcmp(scan_tick(&p),ref,sizeof ref) && p.direct);
    assert(!memcmp(scan_tick(&p),ref,sizeof ref) && p.direct);
    puts("PASS: live mode changes, all depths, two DMA sources, blank and desktop recovery");
}

static void packed_demo(void)
{
    static uint32_t packed[2][IB_WORDS];
    uint32_t status[1024]={0,IB_ID};
    struct hdmi_port p={.status=status,.vga={banks[0],banks[1]},
                        .slot={packed[0],packed[1]}};
    setup();
    cursor.addr=0;
    display.raw[0x84]=128+320;
    display.raw[0x94]=33+256;
    for (unsigned f=1;f<=2;f++) {
        unsigned bpp=1u<<f, mask=(1u<<bpp)-1, bytes=320*256*bpp/8;
        display.raw[0xe0]=0xe000141c | (f<<5);
        for (unsigned k=0;k<4;k++) {
            // Actual linear demo layout, mirrored VRAM, then split VRAM and DRAM.
            unsigned base=k==3 ? RAM : VRAM, bias=k==1 ? 2*MIB-32 : 0;
            unsigned span=k==0 ? 640*480 : bytes, at=k<2 ? 0 : span-16;
            uint8_t *mem=(uint8_t *)(k==3 ? main_ram : video);
            video_ctrl=k==3 ? 0x20 : 0x78;
            video_addr[2]=base+bias;
            video_addr[3]=base+bias+at;
            video_addr[1]=base+bias+span-vidc_transfer(base);
            for (unsigned i=0;i<bytes;i++) mem[(bias+(at+i)%span)%(2*MIB)]=mix();
            ++display.writes;
            unsigned long long before=p.bytes;
            scan_tick(&p);
            assert(p.transport==IB_MODE && !p.direct && p.bpp==bpp && p.width==320 && p.height==256);
            assert(p.bytes-before<=IB_WORDS*4);
            uint8_t *pix=(uint8_t *)packed[p.sent&1];
            for (unsigned x=0;x<320*256;x++) {
                unsigned pos=(bias+(at+x*bpp/8)%span)%(2*MIB);
                unsigned index=(mem[pos]>>((x*bpp)&7))&mask;
                assert(pix[x]==index*17);
            }
            for (unsigned i=0;i<=mask;i++)
                assert(packed[p.sent&1][20480+i]==vidc_rgb(display.palette[i]));
        }
        uint8_t shape[16]={0};
        shape[8]=4; // pen 1 clipped to the top left
        display.palette[3]=display.raw[0x50]=0x500000ff;
        assert(vidc_packed320(out,(struct cursor_view){shape,-1,-1,2})==bpp);
        assert((out[0]&255)==(f==1 ? 0xdd : 0x33));
        video_addr[1]-=16;
        assert(!vidc_packed320(out,(struct cursor_view){0}));
    }
    setup();
    ++display.writes;
    assert(vidc_vga(ref)==8 && !memcmp(scan_tick(&p),ref,sizeof ref));
    puts("PASS: packed 320x256 2/4bpp, every pixel pair, DMA wraps, cursor, 82176-byte cap and VGA return");
}

static void overscan_type(void)
{
    // Exercise each adjacency mask, including six different pens.
    uint8_t src[768], row[640];
    for (unsigned m=0;m<32;m++) {
        uint8_t *s=src+m*6;
        s[0]=17;
        for (unsigned j=1;j<6;j++) s[j]=s[j-1]+((m>>(j-1)&1) ? 0 : 19);
    }
    for (unsigned x=192;x<768;x++) src[x]=src[x%192];
    vidc_overscan_row(row,src);
    for (unsigned i=0;i<128;i++) {
        const uint8_t *s=src+i*6;
        static const unsigned order[4]={2,3,1,4};
        unsigned longest=0, drop=0;
        for (unsigned j=0;j<4;j++) {
            unsigned n=0;
            for (unsigned k=0;k<6;k++) n+=s[k]==s[order[j]];
            if (n>longest) { longest=n; drop=order[j]; }
        }
        for (unsigned j=0;j<5;j++) assert(row[5*i+j]==s[j+(j>=drop)]);
    }

    // Coder's Revenge, 768x288/8, second page at VIDINIT=02036000.
    // Each run tests 128 stems in parallel. Change the background by
    // row to catch vertical addressing errors, then invert the pattern.
    uint32_t status[1024]={0,IB_ID};
    struct hdmi_port p={.status=status,.vga={banks[0],banks[1]}};
    setup();
    display.raw[0x84]=128+768;
    display.raw[0x94]=33+288;
    display.raw[0xf0]=0xf0031060;
    video_addr[1]=VRAM+0x6b800;
    video_addr[3]=VRAM+0x36000;
    cursor.addr=0;
    uint8_t *v=(uint8_t *)video+0x36000;
    for (unsigned phase=0;phase<12;phase++) {
        unsigned column=phase%6, invert=phase>=6 ? 255 : 0;
        for (unsigned y=0;y<288;y++)
            for (unsigned x=0;x<768;x++)
                v[y*768+x]=invert^(x%6==column ? 255 : y%255);
        memcpy(ref,v,768*288);
        ++display.writes;
        uint8_t *pixels=scan_tick(&p);
        assert(p.width==768 && p.height==288 && p.bpp==8 && p.scaled && !p.direct);
        assert(!memcmp(ref,v,768*288));
        for (unsigned y=0;y<480;y++) {
            unsigned sy=(2*y+1)*288/960;
            for (unsigned x=0;x<640;x++)
                assert(pixels[y*640+x]==(invert^(x%5==column-(column>=3) ? 255 : sy%255)));
        }
        for (unsigned k=0;k<256;k++)
            assert(banks[p.sent&1][76800+k]==vidc_rgb(display.palette[k]));
        // An inferred pitch must produce the same result as real overscan.
        display.raw[0x84]=128+640;
        display.raw[0x94]=33+480;
        assert(vidc_raster(out,768)==8 && !memcmp(out,pixels,sizeof out));
        display.raw[0x84]=128+768;
        display.raw[0x94]=33+288;
    }
    puts("PASS: 768x288/8 overscan, all 768 one-pixel stems and gaps, 32 patterns, both banks and all pens");
}

static void overscan(void)
{
    uint32_t status[1024]={0,IB_ID};
    struct hdmi_port p={.status=status,.vga={banks[0],banks[1]}};
    setup();
    rpc_realtime=1;
    cursor.addr=0;
    uint8_t *v=(uint8_t *)video;
    for (unsigned w=640;w>=320;w/=2) {
        unsigned pitch=w*6/5;
        display.raw[0x84]=128+w;
        display.raw[0x94]=33+w*3/4;
        for (unsigned i=0;i<640*480;i++) v[i]=(i%pitch)/4;
        ++display.writes;
        pitch_trace.enabled=0;
        scan_tick(&p);
        assert(!p.pitch && p.width==w);
        pitch_trace.enabled=1;
        p.probe_ms=0;
        scan_tick(&p);
        assert(!p.pitch && p.width==w);
        p.probe_ms=0;
        uint8_t *pixels=scan_tick(&p);
        assert(p.pitch==pitch && p.width==pitch && p.height==288 && p.scaled && !p.direct);
        for (unsigned y=0;y<480;y++)
            for (unsigned x=0;x<640;x++)
                assert(pixels[640*y+x]==(2*x+1)*pitch/1280/4);
        assert(!memcmp(scan_tick(&p),pixels,640*480));
        // Revert promptly when the guest draws a true VGA desktop.
        for (unsigned i=0;i<640*480;i++) v[i]=(i%w)/4;
        ++display.writes;
        p.probe_ms=0;
        scan_tick(&p);
        assert(!p.pitch && p.width==w && p.height==w*3/4);
        // Flat, dotted and unrelated noise must not trip the detector.
        for (unsigned k=0;k<3;k++) {
            for (unsigned i=0;i<640*480;i++) v[i]=!k?0:k==1?(i&1):mix();
            ++display.writes;
            for (unsigned t=0;t<3;t++) {
                p.probe_ms=0;
                scan_tick(&p);
                assert(!p.pitch);
            }
        }
        if (w==640) {
            // Alternating lines of a gradient can even favour a VGA pitch.
            // Two identical pages with enough detail still provide evidence.
            for (unsigned i=0;i<pitch*288;i++)
                v[i]=(i%640)/4+(i/1280)%32;
            memcpy(v+pitch*288,v,640*480-pitch*288);
            ++display.writes;
            for (unsigned t=0;t<3;t++) { p.probe_ms=0; scan_tick(&p); }
            assert(p.pitch==pitch && p.height==288 && p.scaled && !p.direct);
            // Once the duplicated page is gone, retain native scanout.
            memset(v+pitch*288,0,640*480-pitch*288);
            ++display.writes;
            p.probe_ms=0;
            scan_tick(&p);
            assert(!p.pitch && p.width==w);
            // Two copies of the same low-colour checker are insufficient
            // evidence when neighbours favour the VGA pitch.
            for (unsigned i=0;i<640*480;i++) v[i]=((i%640)/4+(i/1280)%32)&1;
            memcpy(v+pitch*288,v,640*480-pitch*288);
            ++display.writes;
            for (unsigned t=0;t<3;t++) { p.probe_ms=0; scan_tick(&p); }
            assert(!p.pitch);
        }
        // Never allow a 384 x 288 expansion beyond a 320 x 240 ring.
        if (w==320) {
            video_addr[1]=VRAM+80*1024-2048;
            for (unsigned i=0;i<640*480;i++) v[i]=(i%pitch)/4;
            ++display.writes;
            for (unsigned t=0;t<3;t++) { p.probe_ms=0; scan_tick(&p); }
            assert(!p.pitch && !vidc_raster(ref,pitch));
        }
    }
    pitch_trace.enabled=0;
    puts("PASS: optional 768/384 x 288 pitch recovery, flat/noise rejection, DMA bounds and desktop return");
}

static void detach(void)
{
    uint32_t status[1024] = {0,IB_ID};
    struct hdmi_port p = { .status = status, .heartbeat_ms = 9, .check_ms = 200 };
    assert(hdmi_online(&p,58));
    status[0] = 1u << 24;
    assert(hdmi_online(&p,99));
    status[0] = 0;
    assert(!hdmi_online(&p,99) && p.detached && hdmi_stop);
    p.detached = hdmi_stop = status[1] = 0;
    assert(!hdmi_online(&p,12) && p.detached && hdmi_stop);
    p.detached = hdmi_stop = 0;
    rpc_drain(&p);
    assert(p.detached && hdmi_stop && !status[PCM_CONTROL] && !status[IB_HEADER]);
    puts("PASS: no publication after stopped heartbeat, signature or input loss");
}

// A mode change must discard the partial measurement. Cross the
// unsigned native counter wrap during the replacement interval.
static void measure(void)
{
    struct rpc_window w={0};
    struct hdmi_port p={.width=640,.height=480,.bpp=8,.acknowledgements=10};
    wimp_init=wimp_idle=1;
    rpc_realtime=0;
    rpc_measure(&w,&p,100);
    assert(!w.ms);
    rpc_realtime=1;
    rpc_measure(&w,&p,1000);
    assert(w.ms==1000);
    p.bpp=4;
    rpc_measure(&w,&p,30999);
    assert(!w.ms);
    p.bpp=8;
    rpc_batch.translated=UINT32_MAX-10;
    rpc_measure(&w,&p,32000);
    rpc_measure(&w,&p,61999);
    assert(w.ms==32000);
    rpc_batch.completed+=150000000;
    rpc_batch.translated+=120000000;
    p.acknowledgements+=1800;
    p.keys=4;
    wimp_idle+=3;
    puts("Synthetic clock fixture for rate accounting");
    rpc_measure(&w,&p,62000);
    assert(w.ms==62000 && w.total==steps && w.events==4 && w.native==rpc_batch.translated);
    puts("PASS: live measurement resets on mode change and spans counter wrap");
}

int main(void)
{
    video = calloc(1,2*MIB);
    main_ram = calloc(1,128*MIB);
    assert(video && main_ram);
    compare();
    modes();
    packed_demo();
    overscan_type();
    overscan();
    detach();
    measure();
    free(video);
    free(main_ram);
    return 0;
}
