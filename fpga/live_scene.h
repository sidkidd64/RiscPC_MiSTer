// SPDX-License-Identifier: GPL-3.0-or-later
// RiscPC HPS live test. One 320 x 240 RGB565 image per call, no FPGA overlays.
#ifndef ICEBIRD_LIVE_SCENE_H
#define ICEBIRD_LIVE_SCENE_H
#include <stdint.h>
#include <math.h>
#include <string.h>

static uint16_t ib_rgb(unsigned r, unsigned g, unsigned b)
{
    return (uint16_t)(((r & 248u) << 8) | ((g & 252u) << 3) | (b >> 3));
}

// Integer interpolation between two 24-bit RGB colours.
static uint16_t ib_shade(unsigned a, unsigned b, unsigned t, unsigned n)
{
    unsigned v = n - t;
    return ib_rgb(((a >> 16)*v + (b >> 16)*t)/n,
                  (((a >> 8)&255)*v + ((b >> 8)&255)*t)/n,
                  ((a & 255)*v + (b & 255)*t)/n);
}

static void ib_span(uint16_t *p, int x, int y, int w, uint16_t color)
{
    if ((unsigned)y >= 240u) return;
    if (x < 0) { w += x; x = 0; }
    if (w > 320-x) w = 320-x;
    for (int i = 0; i < w; ++i) p[y*320+x+i] = color;
}

static void ib_spark(uint16_t *p, int x, int y, int size)
{
    for (int i = size; i > 0; --i) {
        uint16_t c = ib_shade(0xffffff,0x4384cb,i,size);
        ib_span(p,x-i,y,1,c);
        ib_span(p,x+i,y,1,c);
        ib_span(p,x,y-i,1,c);
        ib_span(p,x,y+i,1,c);
    }
    ib_span(p,x,y,1,0xffff);
}

static void ib_landscape(uint16_t *p, uint32_t f)
{
    // Twilight sky and a sliced solar disc.
    for (int y = 0; y < 154; ++y) {
        uint16_t sky = y < 66 ? ib_shade(0x040829,0x311374,y,66) :
            y < 118 ? ib_shade(0x311374,0xd22991,y-66,52) :
                      ib_shade(0xd22991,0xff865f,y-118,36);
        ib_span(p,0,y,320,sky);
    }
    uint32_t seed = 41;
    for (unsigned i = 0; i < 158; ++i) {
        seed = 1664525u*seed + 1013904223u;
        int x = 319 - (int)(((seed >> 16)+(f/((i&3)+1)))%320u);
        int y = (int)(seed%110);
        int phase = (int)((f+seed)%120u);
        if (phase > 60) phase = 120-phase;
        if (phase < 9 && !(i%3)) ib_spark(p,x,y,3-phase/3);
        else ib_span(p,x,y,1,ib_shade(0xffffff,0x5654b1,phase,60));
    }
    for (int y = -42; y <= 42; ++y) {
        if (y > -5 && (y+5)%7 < 1+(y+5)/13) continue;
        int x = (int)sqrtf((float)(42*42-y*y));
        ib_span(p,246-x,104+y,2*x+1,ib_shade(0xfffb9f,0xff3654,y+42,84));
    }

    // Layers of ice floes with contrasting sunward facets.
    static const int heights[] = {
        18,36,23,51,13,35,20,23,8,19,37,29,53,21,34,11,
        22,27,19,52,10,26,12,23,15,37,13,40,26,8,23,10
    };
    for (int layer = 0; layer < 2; ++layer) {
        for (int x = 0; x < 320; ++x) {
            unsigned k = (unsigned)x + f/(layer ? 2 : 5) + 71u*layer;
            int a = heights[(k/21)%32], b = heights[(k/21+1)%32];
            int h = a + (b-a)*(int)(k%21)/21;
            h = layer ? h*2/3 : h;
            uint16_t side = layer ? (a>b ? 0x210f : 0x0867)
                                  : (a>b ? 0x8238 : 0x4a13);
            for (int y = 154-h; y < 154; ++y)
                p[y*320+x] = (y == 154-h && a>b) ? (layer ? 0x251e : 0xfabd) : side;
        }
    }

    // A scrolling perspective floor. All motion is locked to the frame index.
    for (int d = 0; d < 64; ++d) {
        int y = d+154;
        ib_span(p,0,y,320,ib_shade(0x411664,0x060825,d,63));
        uint16_t grid = ib_shade(0xc232c9,0x18beeb,d,63);
        for (int i = -5; i <= 5; ++i) {
            int x = 160+i*(d+8)*3/4;
            int x1 = 160+i*(d+9)*3/4;
            ib_span(p,x1<x ? x1 : x,y,i==0 ? 1 : (x1<x ? x-x1 : x1-x),grid);
        }
    }
    for (int i = 0; i < 13; ++i) {
        int d = (int)(960.0f/(15+i*9-(int)(f%45)/5.0f))-8;
        if (d>=0 && d<64) ib_span(p,0,154+d,320,ib_shade(0xf65dbf,0x24dafa,d,63));
    }
    ib_span(p,0,154,320,ib_rgb(255,168,216));
}

struct ib_point { int x,y,z; };

static void ib_edge(uint16_t *p, struct ib_point a, struct ib_point b)
{
    int dx=b.x-a.x, dy=b.y-a.y;
    int n = dx<0 ? -dx : dx, m = dy<0 ? -dy : dy;
    if (m>n) n=m;
    for (int i=0; i<=n && n; ++i)
        ib_span(p,a.x+i*dx/n,a.y+i*dy/n,1,0xefff);
}

static void ib_facet(uint16_t *p, struct ib_point a, struct ib_point b,
                     struct ib_point c, int low)
{
    int dx=b.x-a.x, dy=b.y-a.y, ex=c.x-a.x, ey=c.y-a.y;
    int nz=dx*ey-dy*ex;
    if (nz <= 0) return;
    int nx=dy*(c.z-a.z)-(b.z-a.z)*ey;
    int ny=(b.z-a.z)*ex-dx*(c.z-a.z);
    float diffuse = (float)(nz-nx-ny) /
                    sqrtf(3.0f*(float)(nx*nx+ny*ny+nz*nz));
    unsigned light = diffuse>0.0f ? (unsigned)(diffuse*100) : 0;
    if (light>100) light=100;
    unsigned base = low ? 0x20105e : 0x071c64;
    unsigned tip = low ? 0xc768ff : 0x36efff;
    struct ib_point v[3] = {a,b,c};
    int top=a.y, bottom=a.y;
    for (int i=1;i<3;i++) {
        if (v[i].y<top) top=v[i].y;
        if (v[i].y>bottom) bottom=v[i].y;
    }
    for (int y=top; y<bottom; ++y) {
        int l=320,r=0;
        for (int i=0; i<3; ++i) {
            struct ib_point q=v[i], t=v[(i+1)%3];
            if ((q.y<=y)==(t.y<=y)) continue;
            int x=q.x+(t.x-q.x)*(y-q.y)/(t.y-q.y);
            if (x<l) l=x;
            if (x>r) r=x;
        }
        unsigned mix = light * 3 / 4 + 25u*(bottom-y)/(bottom-top);
        ib_span(p,l,y,r-l+1, mix>80 ? ib_shade(tip,0xffffff,mix-80,20)
                                     : ib_shade(base,tip,mix,80));
    }
    ib_edge(p,a,b);
    ib_edge(p,b,c);
    ib_edge(p,c,a);
}

static void ib_gem(uint16_t *p, uint32_t f)
{
    const float tau=6.28318530718f;
    float t = (f%360u)*(tau/360);
    float tilt = .48f*sinf(t*2), s=sinf(tilt), c=cosf(tilt);
    int cx=142+(int)(31*sinf(t)), cy=116+(int)(8*cosf(3*t));
    struct ib_point v[8];
    for (int i=0;i<8;i++) {
        float a=t*2+i*(tau/6);
        float x=i<6 ? 42*cosf(a) : 0, z=i<6 ? 42*sinf(a) : 0;
        float y=i<6 ? 0 : (i==6 ? -56 : 56);
        float xx=x*c-y*s, yy=x*s+y*c;
        float b=.36f*cosf(t*3);
        v[i]=(struct ib_point){cx+(int)xx,cy+(int)(yy*cosf(b)-z*sinf(b)),
                              (int)(yy*sinf(b)+z*cosf(b))};
    }
    for (int y=-5; y<=5; ++y) {
        int w=33-y*y;
        ib_span(p,cx-w,185+y,w*2,ib_shade(0x5bddff,0x26165e,y*y,25));
    }
    for (int i=0;i<6;i++) {
        ib_facet(p,v[6],v[i],v[(i+1)%6],0);
        ib_facet(p,v[7],v[(i+1)%6],v[i],1);
    }
    ib_spark(p,v[6].x,v[6].y,4);
}

static void ib_logo(uint16_t *p, uint32_t f)
{
    static const unsigned char glyph[][7] = {
        {126,99,99,126,120,110,103}, // R
        {127,127,28,28,28,127,127},  // I
        {63,127,96,62,3,127,126},    // S
        {63,127,96,96,96,127,63},    // C
        {126,99,99,126,96,96,96},    // P
        {63,127,96,96,96,127,63}     // C
    };
    const int letters=sizeof glyph/sizeof glyph[0];
    const int left=(320-(34*(letters-1)+28+9))/2;
    for (int pass=0; pass<3; ++pass)
        for (int i=0; i<letters; ++i) {
            int bob=(int)(3.5f*sinf((float)(f%180u)*0.034906585f+i*.65f));
            for (int row=0; row<28; row++) {
                int y = 16+bob+row;
                uint16_t color = row<14 ? ib_shade(0xffffff,0x33b5ff,row,13)
                                         : ib_shade(0x102eab,0x78feff,row-14,13);
                for (int col=0;col<7;col++) {
                    if (!(glyph[i][row/4] & (64>>col))) continue;
                    int x=left+34*i+4*col+(27-row)/3;
                    if (!pass) {
                        for (int k=-1;k<=5;k++) ib_span(p,x-3,y+k,7,0x0866);
                    } else if (pass==1) {
                        ib_span(p,x-1,y-1,6,0xefff);
                        ib_span(p,x-1,y+1,6,0xefff);
                    } else ib_span(p,x,y,4,color);
                }
            }
        }
}

// Five-pixel-high status type. Glyph indices 0..9 followed by HPSLIVE.#
static void ib_text(uint16_t *p, int x, const char *ids, uint16_t ink)
{
    static const char alphabet[] = "0123456789HPSLIVE.#";
    static const uint16_t rows[] = {
        075557,026227,071747,071717,055711,074717,074757,071111,075757,075717,
        055755,075744,074717,044447,072227,055552,074647,000002,057575
    };
    for (;*ids;ids++,x+=8) {
        const char *key=strchr(alphabet,*ids);
        if (!key) continue;
        unsigned data=rows[key-alphabet];
        for (int i=0;i<15;i++) if (data & (1u<<(14-i))) {
            ib_span(p,x+i%3*2,224+i/3*2,2,ink);
            ib_span(p,x+i%3*2,225+i/3*2,2,ink);
        }
    }
}

static void render_frame(uint16_t *pixels, uint32_t frame)
{
    ib_landscape(pixels,frame);
    ib_gem(pixels,frame);
    ib_logo(pixels,frame);

    for (int y=218;y<240;y++) ib_span(pixels,0,y,320,0x0865);
    ib_span(pixels,0,218,320,0x4d39);
    for (int y=226;y<232;y++) ib_span(pixels,10,y,6,frame%60<35 ? 0x4ff8 : 0x1c12);
    ib_text(pixels,22,"HPS LIVE",0xafff);
    ib_text(pixels,134,"V0.0.43",0x6dfe);
    char count[10]="#00000000";
    for (int i=8;i>0;i--) {
        count[i]=(char)('0'+frame%10);
        frame/=10;
    }
    ib_text(pixels,240,count,0xfd8b);
}
#endif
