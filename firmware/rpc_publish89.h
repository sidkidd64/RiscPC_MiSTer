// SPDX-License-Identifier: GPL-2.0-only
// For a 320xH indexed scan each guest index generates two identical
// pixels per output row. Keep the two slot shadows in guest coordinates.
// Differences are exact and include the composed pointer. No DDR read,
// no hash or probabilistic shortcut. A separate size tag prevents the
// ordinary VGA converter from using a compact shadow as a full image.
enum { INDEX_PAL89=480, INDEX_TAG89=0x890000 };
_Static_assert(sizeof(((struct hdmi_port *)0)->pending)>INDEX_PAL89,
               "one mark per source line and the palette");

static inline void hdmi_store89(volatile uint32_t *dst,const uint32_t *src,unsigned n)
{
    // Match the link's original aligned, volatile 32-bit access size.
    for (unsigned j=0;j<n;j+=4) {
        dst[j]=src[j]; dst[j+1]=src[j+1];
        dst[j+2]=src[j+2]; dst[j+3]=src[j+3];
    }
}

// 64 guest indices -> 128 output bytes. A half block never straddles
// an output row. Expand once even if two or more rows need the data.
static inline void hdmi_expand89(uint32_t *restrict dst,const uint8_t *restrict src,
                                  unsigned n)
{
    uint8_t *out=(uint8_t*)dst;
    for (unsigned i=0;i<n;i++) out[i*2]=out[i*2+1]=src[i];
}

static void hdmi_publish89(struct hdmi_port *p,unsigned bank,
                            const uint32_t *frame,uint32_t *shadow)
{
    unsigned h=p->height,bit=1u<<bank;
    unsigned tag=INDEX_TAG89+h;
    int full=p->size[bank]!=tag;
    volatile uint32_t *out=p->vga[bank];
    unsigned bytes=0;
    for (unsigned sy=0;sy<h;sy++) {
        if (!(p->pending[sy]&bit) && !full) continue;
        p->pending[sy]&=~bit;
        const uint8_t *in=(const uint8_t*)frame+sy*320;
        uint8_t *old=(uint8_t*)shadow+sy*320;
        if (!full && !memcmp(old,in,320)) continue;
        unsigned top=p->top89[sy],bottom=p->top89[sy+1];
        uint32_t scratch[160] __attribute__((aligned(16)));
        // A 320-byte row has five independent lanes. Whole-frame redraws
        // normally change all five. Sparse writes skip unchanged lanes.
        unsigned mask=31;
        if (!full) {
            for (unsigned j=0;j<5;j++)
                if (!memcmp(old+64*j,in+64*j,64)) mask^=1u<<j;
        }
        if (mask==31) {
            memcpy(old,in,320);
            hdmi_expand89(scratch,in,320);
            for (unsigned y=top;y<bottom;y++) hdmi_store89(out+y*160,scratch,160);
            bytes+=(bottom-top)*640;
        } else {
            for (;mask;mask&=mask-1) {
                unsigned i=__builtin_ctz(mask);
                memcpy(old+i*64,in+i*64,64);
                hdmi_expand89(scratch,in+i*64,64);
                for (unsigned y=top;y<bottom;y++)
                    hdmi_store89(out+y*160+i*32,scratch,32);
                bytes+=(bottom-top)*128;
            }
        }
    }
    if (full || (p->pending[INDEX_PAL89]&bit)) {
        p->pending[INDEX_PAL89]&=~bit;
        for (unsigned j=76800;j<VGA_WORDS;j+=64) {
            if (!full && !memcmp(frame+j,shadow+j,256)) continue;
            memcpy(shadow+j,frame+j,256);
            hdmi_store89(out+j,frame+j,64);
            bytes+=256;
        }
    }
    p->bytes+=bytes;
    p->size[bank]=tag;
}
