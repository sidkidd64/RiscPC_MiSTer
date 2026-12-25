// SPDX-License-Identifier: GPL-2.0-only
// Check every word-aligned backing candidate in and around a 2 MiB VRAM
// allocation against the original bounds and alignment rules. test_video69
// independently covers every guest byte offset on valid pages.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE78(c) do { if (!(c)) fatal("Pixel78 line %d: %s\n",__LINE__,#c); } while (0)

enum { BYTES78=2*MIB, WORDS78=BYTES78/4, PAGES78=BYTES78/1024 };
static uint32_t *arena78, *oracle78;
static uint8_t marks78[BYTES78/8], dirt78[PAGES78];

static unsigned test78(unsigned byte, unsigned trace)
{
    memset(arena78,0x5a,3*BYTES78);
    memset(oracle78,0x5a,3*BYTES78);
    memset(touched,0xa5,sizeof touched);
    memset(marks78,0xa5,sizeof marks78);
    memset(vram_dirty,0,sizeof vram_dirty);
    memset(dirt78,0,sizeof dirt78);
    pitch_trace.enabled=trace;
    pitch_trace.low=BYTES78;
    pitch_trace.high=pitch_trace.words=pitch_trace.bytes=0;
    unsigned lo=BYTES78,hi=0,accepted=0,zeros=0,last=0;
    // Force carries in the 64-bit counters and wrap the two 32-bit counters.
    const unsigned long long start=0xfffffffeULL;
    vram_writes=zero_stores=start;
    rpc_batch.native_vram=byte_stores=0xfffffffeu;
    last_store_pc=0;
    for (unsigned i=0;i<3*WORDS78;i++) {
        unsigned off=(i-WORDS78)*4u;
        uint32_t *backing=arena78+i;
        unsigned expect=off<BYTES78 && !(off&1023);
        unsigned page=off>>10, va=0x02100000u+(page*37u+3);
        unsigned value=(i&0x200u) ? 0u : (0x12340000u|(page&255u));
        unsigned pc=0x8000u+4*i;
        if (expect) {
            unsigned idx=backing_page(VRAM+off+(page&7)*BYTES78);
            table_used[idx]=1;
            REQUIRE78(!rpc_pixel_write(backing,va,~value,pc|byte));
            table_used[idx]=0;
            unsigned pos=off+(va&(byte ? 1023u:1020u));
            unsigned width=byte ? 1:4;
            if (byte) ((uint8_t *)(oracle78+WORDS78))[pos]=(uint8_t)value;
            else oracle78[WORDS78+pos/4]=value;
            marks78[pos>>3]|=((1u<<width)-1)<<(pos&7);
            dirt78[page]=1;
            zeros+=(byte ? (uint8_t)value : value)==0;
            last=pc;
            if (trace && pos<lo) lo=pos;
            if (trace && pos+width>hi) hi=pos+width;
            ++accepted;
        }
        REQUIRE78(rpc_pixel_write(backing,va,value,pc|byte)==expect);
        REQUIRE78(vram_writes==start+accepted && zero_stores==start+zeros);
        REQUIRE78(last_store_pc==last && byte_stores==0xfffffffeu+byte*accepted);
        REQUIRE78(rpc_batch.native_vram==0xfffffffeu+accepted);
    }
    REQUIRE78(accepted==PAGES78);
    REQUIRE78(pitch_trace.low==lo && pitch_trace.high==hi);
    REQUIRE78(pitch_trace.words==trace*(1-byte)*accepted);
    REQUIRE78(pitch_trace.bytes==trace*byte*accepted);
    REQUIRE78(!memcmp(arena78,oracle78,3*BYTES78));
    REQUIRE78(!memcmp(touched,marks78,sizeof marks78));
    REQUIRE78(!memcmp(vram_dirty,dirt78,sizeof dirt78));
    return 3*WORDS78+PAGES78;
}

int main(void)
{
    arena78=malloc(3*BYTES78);
    oracle78=malloc(3*BYTES78);
    REQUIRE78(arena78 && oracle78);
    video=arena78+WORDS78;
    unsigned count=0;
    for (unsigned b=0;b<2;b++) for (unsigned t=0;t<2;t++) count+=test78(b,t);
    free(arena78);
    free(oracle78);
    printf("PASS: %u pixel backing checks, both widths, pitch, table aliases and counter carries\n",count);
    return 0;
}
