// SPDX-License-Identifier: GPL-2.0-only
// Alternate VIDC20 raster sizes. Only entered after native, packed, pitch
// and 320x480/16 scanout have declined a frame. Both DDR banks retain their
// existing format, so a change of guest mode needs no new FPGA timing.

// Sample at pixel centres. Keep hard edges on magnification. On reduction,
// the adjacent source pixel always exists and contributes at most 255/256.
// The two taps per axis cover every source pixel up to a 2:1 reduction.
static unsigned mode87_position(unsigned i, unsigned src, unsigned dst)
{
    unsigned n=(2*i+1)*src;
    return src<=dst ? (n/(2*dst))<<8 : (n-dst)*128/dst;
}

static uint32_t mode87_mix(uint32_t a, uint32_t b, unsigned t)
{
    // Red and blue are separated by a byte so their sums never carry.
    unsigned rb=(a&0xff00ff)*(256-t)+(b&0xff00ff)*t+0x800080;
    unsigned g=(a&0xff00)*(256-t)+(b&0xff00)*t+0x8000;
    return ((rb>>8)&0xff00ff) | ((g>>8)&0xff00);
}

static int mode87_cursor(struct cursor_view c, int first, int last)
{
    return c.shape && last>=c.y && first<c.y+c.height;
}

// Same guest address, layout and palette. A clean line is still invalid
// when the old or the new hardware pointer overlaps either source line.
static int mode87_dirty(struct hdmi_port *p, struct cursor_view c, unsigned offset,
                        unsigned stride, unsigned first, unsigned last)
{
    if (mode87_cursor(p->pointer,first,last) || mode87_cursor(c,first,last)) return 1;
    unsigned lo=(offset+first*stride)>>10;
    unsigned hi=(offset+(last+1)*stride-1)>>10;
    return memchr(vram_dirty+lo,1,hi-lo+1)!=NULL;
}

static unsigned hdmi_scale87(struct hdmi_port *p, uint32_t *out, struct cursor_view c,
                              unsigned *transport, int same_dma)
{
    unsigned ctrl=display.raw[0xe0], bpp=vidc_depth(ctrl);
    unsigned w=(display.raw[0x84]&0x3ffe)-(display.raw[0x83]&0x3ffe);
    unsigned h=(display.raw[0x94]&0x1fff)-(display.raw[0x93]&0x1fff);
    // Keep fast low-resolution indexed paths, including 768x288 diskmags.
    // On older links the general indexed VGA converter remains available.
    int svga=p->svga && (w>=800 || h>480);
    if (!p->rgb_cap || (!svga && bpp<=8)) return vidc_scaled(out);
    if (!ctrl || !(video_ctrl&0x20) || display.bounds!=15 || !bpp ||
        w<128 || w>2048 || h<96 || h>2048 || ((w*bpp)&7)) return 0;
    unsigned stride=w*bpp/8;
    uint32_t init=video_addr[3]&0x1fffffffu, start=video_addr[2], end=vidc_end(init);
    if (vidc_dram(init) ? !vidc_dram_valid(stride*h,init,start,end)
                        : !vidc_dma_valid(stride*h,init,start,end)) return 0;

    *transport=svga ? RGB_SVGA_MODE : RGB_VGA_MODE;
    unsigned width=svga ? 800 : 640, height=svga ? 600 : 480;
    unsigned dw=width, dh=height;
    // The old numbered modes use non-square pixels on a 4:3 monitor.
    // Fit large square-pixel desktops instead, e.g. 1280x1024 -> 750x600.
    if (w>=800 && h>=600) {
        if (w*height>h*width) dh=(width*h+w/2)/w;
        else dw=(height*w+h/2)/h;
    }
    unsigned left=(width-dw)/2, top=(height-dh)/2;
    int partial=same_dma && p->visible_pages && p->scaled && p->transport==*transport &&
                p->width==w && p->height==h && p->bpp==bpp &&
                !memcmp(p->palette,display.palette,sizeof p->palette);
    hdmi_audio_begin(p);
    if (!partial) {
        memcpy(p->palette,display.palette,sizeof p->palette);
        if (dw!=width || dh!=height) memset(out,0,width*height*sizeof *out);
    }
    uint32_t palette[256];
    if (bpp>8) vidc_lut_init(&p->lut);
    else for (unsigned i=0; i<(1u<<bpp); ++i) palette[i]=vidc_rgb(display.palette[i]);

    // Decode at most once per source line. Overlay the cursor in guest
    // coordinates before filtering so a thin cursor isn't sampled away.
    uint32_t sx[800], decoded[2048], rows[2][800];
    uint8_t scratch[2048*4];
    unsigned tags[2]={2048,2048};
    for (unsigned x=0; x<dw; ++x) sx[x]=mode87_position(x,w,dw);
    for (unsigned y=0; y<dh; ++y) {
        if (!(y&15)) hdmi_audio_check(p);
        unsigned pos=mode87_position(y,h,dh), sy=pos>>8, fy=pos&255;
        unsigned last=sy+(fy!=0);
        if (partial && !mode87_dirty(p,c,init&(2*MIB-1),stride,sy,last)) continue;
        for (unsigned line=sy; line<=last; ++line) {
            unsigned k=line&1;
            if (tags[k]==line) continue;
            const uint8_t *src=vidc_row(init+line*stride,start,end,stride,scratch);
            if (bpp>8) vidc_truecolour(decoded,src,w,bpp,&p->lut);
            else if (bpp==8) {
                for (unsigned x=0; x<w; ++x) decoded[x]=palette[src[x]];
            } else {
                unsigned mask=(1u<<bpp)-1;
                for (unsigned x=0; x<w; ++x) {
                    unsigned bit=x*bpp;
                    decoded[x]=palette[(src[bit/8]>>(bit&7))&mask];
                }
            }
            if (mode87_cursor(c,line,line)) {
                struct cursor_view cursor_line=c;
                cursor_line.y-=(int)line;
                vidc_pointer(decoded,cursor_line,w,1,NULL,1);
            }
            if (w>dw) {
                for (unsigned x=0; x<dw; ++x) {
                    unsigned i=sx[x]>>8;
                    rows[k][x]=mode87_mix(decoded[i],decoded[i+1],sx[x]&255);
                }
            } else if (w==dw) memcpy(rows[k],decoded,dw*sizeof *decoded);
            else for (unsigned x=0; x<dw; ++x) rows[k][x]=decoded[sx[x]>>8];
            tags[k]=line;
        }
        uint32_t *dst=out+(y+top)*width+left;
        const uint32_t *a=rows[sy&1], *b=rows[last&1];
        if (!fy) memcpy(dst,a,dw*sizeof *dst);
        else for (unsigned x=0; x<dw; ++x) dst[x]=mode87_mix(a[x],b[x],fy);
    }
    p->pointer=c;
    return bpp;
}
