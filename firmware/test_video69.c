// SPDX-License-Identifier: GPL-2.0-only
// Exercise the exact leaf called by the A32 continuation. test_pixels
// and test_vram68 cover its caller and live guest registers separately.
#define main firmware_main
#include "icebird.c"
#undef main
#define CHECK(c) do { if (!(c)) fatal("Pixel leaf test line %d: %s\n",__LINE__,#c); } while (0)

static void check_range(unsigned bytes)
{
    memset(video,0xcc,2*MIB);
    memset(vram_dirty,0,sizeof vram_dirty);
    memset(touched,0,sizeof touched);
    vram_writes=zero_stores=byte_stores=last_store_pc=0;
    pitch_trace.enabled=1;
    pitch_trace.low=2*MIB;
    pitch_trace.high=pitch_trace.words=pitch_trace.bytes=0;
    unsigned before=rpc_batch.native_vram;
    unsigned zeros=0;
    for (unsigned off=0;off<2*MIB;off++) {
        uint32_t *p=video+((off&~1023u)>>2);
        unsigned value=(off*0x12345u)^0xfe12u;
        if (!(off&255)) value=0;
        unsigned va=0x03400000u+off;
        unsigned pos=bytes ? off : off&~3u;
        unsigned site=0x10000+(off&252);
        unsigned v=bytes ? (uint8_t)value : value;
        zeros+=v==0;
        CHECK(rpc_pixel_write(p,va,value,site|bytes));
        CHECK((bytes ? ((uint8_t *)video)[off] : video[off>>2])==v);
        CHECK(vram_dirty[off>>10] && last_store_pc==site);
        CHECK(pitch_trace.low==0 && pitch_trace.high==pos+(bytes ? 1:4));
        CHECK(touched[off>>3]==(1u<<((pos&7)+(bytes ? 1:4)))-1u);
    }
    CHECK(vram_writes==2*MIB && zero_stores==zeros);
    CHECK(byte_stores==bytes*2*MIB && pitch_trace.bytes==byte_stores);
    CHECK(pitch_trace.words==vram_writes-byte_stores);
    CHECK(rpc_batch.native_vram-before==vram_writes);
}

int main(void)
{
    video=calloc(1,2*MIB);
    main_ram=calloc(1,MIB);
    CHECK(video && main_ram);
    for (unsigned b=0;b<2;b++) check_range(b);
    unsigned before=rpc_batch.native_vram;
    for (unsigned i=0;i<2048;i++) {
        uint32_t *page=video+i*256;
        unsigned mirror=VRAM+(i&7)*2*MIB+i*1024;
        unsigned idx=backing_page(mirror);
        table_used[idx]=1;
        uint32_t old=page[0];
        CHECK(!rpc_pixel_write(page,mirror,~old,0x108));
        CHECK(!rpc_pixel_write(page,mirror,~old,0x109));
        CHECK(page[0]==old);
        table_used[idx]=0;
        CHECK(!rpc_pixel_write(page+1,mirror,1,0x100));
    }
    CHECK(!rpc_pixel_write(main_ram,0,0x42,0) && !main_ram[0]);
    CHECK(!rpc_pixel_write(video+2*MIB/4,0,1,0));
    CHECK(rpc_batch.native_vram==before && vram_writes==2*MIB);
    puts("PASS: 4194304 byte/word VRAM offsets, mirror tables, pitch, coverage and bounds");
    free(video);free(main_ram);
    return 0;
}
