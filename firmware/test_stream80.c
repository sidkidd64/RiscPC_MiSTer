// SPDX-License-Identifier: GPL-2.0-only
// Differential audit of the tracked STM leaf. The emitter has already
// matched the primary write tag and excluded the executing page.
// Run with the previous two engines too, using their original STM path.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE80(x) do { if (!(x)) fatal("STM80 failed at line %d\n",__LINE__); } while (0)

static unsigned digest80, accepted80;
static void check80(unsigned list,unsigned trial)
{
    unsigned width=4*__builtin_popcount(list);
    unsigned page=(list*17+trial*3)&2047;
    unsigned offset=trial<2 ? (list*4)%(1028-width) : 1024-width;
    unsigned pc=0x3800000+(list<<2);
    unsigned va=VRAM+((list&7)*2*MIB)+(page<<10)+offset+trial;
    unsigned pos=page*1024+offset;
    uint32_t *dst=video+256*page;
    uint32_t gold[256];
    uint8_t marks[128];
    memset(dst,0xcc,sizeof gold);
    memset(gold,0xcc,sizeof gold);
    memset(marks,0x55,sizeof marks);
    memset(touched+128*page,0x55,sizeof marks);
    vram_dirty[page]=0;
    pitch_trace.enabled=trial&1;
    pitch_trace.low=2*MIB;
    pitch_trace.high=pitch_trace.words=pitch_trace.bytes=0;
    unsigned zeros=0,bytes=0;
    for (unsigned r=0;r<15;r++) if (list&(1u<<r)) {
        uint32_t w=arm.reg[r];
        unsigned at=offset+bytes;
        gold[at/4]=w;
        marks[at>>3]|=15u<<(at&4);
        bytes+=4;
        zeros+=w==0;
    }
    REQUIRE80(bytes==width);
    unsigned long long initial=0xfffffffeull;
    zero_stores=vram_writes=initial;
    last_store_pc=0; byte_stores=7; vram_batches=0;
    rpc_batch.native_stm=UINT32_MAX;
    uint32_t pa;
    REQUIRE80(mapped_word(va,2,&pa)==dst+(offset>>2));
    REQUIRE80(rpc_entry(va,2)->tag==(rpc_tag(va)|RPC_TRACKED));
#ifdef RPC_STM80
    // A write grant may be tracked because of descriptor use. Reject
    // all such attempts, along with crossing, unaligned and RAM backings.
    table_used[backing_page(pa)]=1;
    REQUIRE80(!rpc_stm_page80(list,va,pc,dst));
    table_used[backing_page(pa)]=0;
    REQUIRE80(!rpc_stm_page80(list,va,pc,dst+1));
    REQUIRE80(!rpc_stm_page80(list,va,pc,main_ram));
    if (width>4) REQUIRE80(!rpc_stm_page80(list,va|1020,pc,dst));
    REQUIRE80(rpc_batch.native_stm==UINT32_MAX && !vram_batches && !vram_dirty[page]);
    REQUIRE80(rpc_stm_page80(list,va,pc,dst));
    REQUIRE80(!rpc_batch.native_stm);
#else
    REQUIRE80(rpc_vram_stm(0xe8880000|list,va&~3u,pc));
#endif
    REQUIRE80(vram_writes==initial+width/4 && zero_stores==initial+zeros);
    REQUIRE80(last_store_pc==pc && vram_batches==1 && byte_stores==7);
    REQUIRE80(vram_dirty[page] && !memcmp(gold,dst,sizeof gold));
    REQUIRE80(!memcmp(marks,touched+128*page,sizeof marks));
    REQUIRE80(pitch_trace.low==((trial&1) ? pos : 2*MIB));
    REQUIRE80(pitch_trace.high==((trial&1) ? pos+width : 0));
    REQUIRE80(pitch_trace.words==((trial&1) ? width/4 : 0) && !pitch_trace.bytes);
    digest80=digest80*31+dst[offset/4]+dst[(offset+width)/4-1]+zeros;
    ++accepted80;
}

int main(void)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    REQUIRE80(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=watch_ram=1;
    arm_reset(CPUModel_SA110); rpc_batch.trace=0; cp_count=32;
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    rpc_stream_mode(1);
    for (unsigned r=0;r<15;r++) arm.reg[r]=(r%3)*0x91234567u+r*(r%3);
    for (unsigned list=1;list<=0x7fff;list++)
        for (unsigned trial=0;trial<4;trial++) check80(list,trial);
    printf("PASS: %u VRAM STM transfers, every non-PC list, mirror, alignment, coverage, pitch and carries digest=%08x\n",
           accepted80,digest80);
    free(image);free(main_ram);free(video);
    return 0;
}
