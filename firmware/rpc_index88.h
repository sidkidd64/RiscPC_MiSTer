// SPDX-License-Identifier: GPL-2.0-only
// 320 x H, 8bpp. Preserve the existing 640x480 indexed wire format.
// Compare once in guest-sized rows after composing the cursor. A flip to
// a different DMA base is allowed: the old bytes are a reference, never
// a memory grant. Neither the old nor the new page has to be aligned.
static unsigned hdmi_index88(struct hdmi_port *p,uint32_t *out,struct cursor_view c,
                              unsigned previous)
{
    unsigned w=(display.raw[0x84]&0x3ffe)-(display.raw[0x83]&0x3ffe);
    unsigned h=(display.raw[0x94]&0x1fff)-(display.raw[0x93]&0x1fff);
    unsigned addr=video_addr[3]&0x1fffffffu,offset=(addr-VRAM)&(2*MIB-1);
    unsigned end=vidc_end(addr);
    if (w!=320 || h<96 || h>480 || display.bounds!=15 || !(video_ctrl&0x20) ||
        vidc_depth(display.raw[0xe0])!=8 || addr-VRAM>=16*MIB ||
        !vidc_dma_valid(320*h,addr,video_addr[2],end) || addr+320*h>end ||
        offset+320*h>2*MIB) return 0;
    // The port's output frame also has single-emulator lifetime. A change
    // of dimensions or any other converter invalidates the entire record.
    uint8_t (*prior)[320]=(uint8_t (*)[320])out;
    int full=!previous || h!=p->height;
    if (full) {
        memset(p->pending,3,INDEX_PAL89+1);
        // Precompute the exact centre-sampled vertical spans. Each source
        // line contributes at least once for 96 <= height <= 480.
        p->top89[0]=0;
        for (unsigned sy=0,y=0;sy<h;sy++) {
            do { ++y; } while (y<480 && (2*y+1)*h < (sy+1)*960);
            p->top89[sy+1]=y;
        }
    }
    p->indexed88=1;
    p->direct=0;
    p->delta88=full;
    ++p->scans88;
    uint32_t *pal=out+640*480/4;
    for (unsigned i=0;i<256;i++) {
        unsigned rgb=vidc_rgb(display.palette[i]);
        if (full || pal[i]!=rgb) {
            pal[i]=rgb;
            p->pending[INDEX_PAL89]=3;
            p->delta88=1;
        }
    }
    unsigned pens[4]={0};
    if (c.shape) for (unsigned i=1;i<4;i++)
        pens[i]=vidc_nearest(pal,256,vidc_rgb(display.raw[0x40+16*i]));
    const uint8_t *base=(const uint8_t *)video+offset;
    for (unsigned sy=0;sy<h;sy++) {
        const uint8_t *src=base+sy*320;
        uint8_t line[320];
        if (c.shape && (int)sy>=c.y && (int)sy-c.y<c.height) {
            const uint8_t *q=c.shape+((int)sy-c.y)*8;
            memcpy(line,src,320);
            for (unsigned i=0;i<32;i++) {
                unsigned x=c.x+i,pen=(q[i/4]>>(2*(i&3)))&3;
                if (x<320 && pen) line[x]=pens[pen];
            }
            src=line;
        }
        if (!full && !memcmp(src,prior[sy],320)) continue;
        memcpy(prior[sy],src,320);
        ++p->rows88;
        p->delta88=1;
        p->pending[sy]=3;
    }
    return 8;
}
