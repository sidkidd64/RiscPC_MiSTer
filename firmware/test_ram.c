// SPDX-License-Identifier: GPL-2.0-only
// ROM-free checks for the two cold-boot memory profiles on Cortex-A9.
#define main firmware_main
#include "icebird.c"
#undef main

#define CHECK(c) do { if (!(c)) fatal("RAM check failed at %d: %s\n",__LINE__,#c); } while (0)
enum { SECOND = 0x18000000, TOP = 0x20000000, TABLE = 0x1c000000 };

static void check_dma(void)
{
    static uint32_t out[VGA_WORDS];
    uint8_t *pixels = (uint8_t *)out;
    display.bounds = 15;
    display.raw[0x84] = 320;
    display.raw[0x94] = 240;
    display.raw[0xe0] = 0xe0001474;
    video_ctrl = 0x20;
    video_addr[1] = video_addr[3] = TOP - 16;
    video_addr[2] = TOP - 320*240;
    rpc_write8(TOP-16,73);
    rpc_write8(TOP-1,74);
    rpc_write8(video_addr[2],75);
    CHECK(vidc_raster(out,0)==8 && pixels[0]==73 && pixels[31]==74 && pixels[32]==75);
    video_addr[2] = RAM;
    CHECK(!vidc_raster(out,0));
    display.raw[0x86] = display.raw[0x96] = 1;
    display.raw[0x97] = 3;
    cursor.addr = TOP-16;
    CHECK(cursor_view().shape == (uint8_t *)main_ram + rpc_ram_bytes-16);
    cursor.addr += 4;
    CHECK(!cursor_view().shape);
    cursor.addr = 0;
    rpc_audio_selftest(); // consumes the last 16 bytes, rejects the next page
}

// Execute a small loop in the very last 1 KiB page through a lower VA.
static void execute(unsigned va, unsigned delta)
{
    arm.reg[15] = va+8;
    arm.reg[0] = 0;
    for (unsigned i=0;i<32;++i) {
        CHECK(arm_exec()==200 && !arm.event);
        CHECK(arm.reg[0]==(i+1)*100*delta && PC==va);
    }
}

static void check_aliases(void)
{
    enum { CODE=0x01000000, ALIAS=0x01400000, OFF=MIB-1024 };
    uint32_t entry = TABLE + 4*(CODE>>20);
    rpc_write32(entry,(TOP-MIB)|0xc02);
    rpc_write32(TABLE + 4*(ALIAS>>20),(TOP-MIB)|0xc02);
    rpc_write32(TABLE + 4*(TABLE>>20),TABLE|0xc02);
    rpc_write32(TOP-1024,0xe2800001); // ADD r0,r0,#1
    rpc_write32(TOP-1020,0xeafffffd); // B back
    rpc_write32(SECOND+OFF,0xe2800003);
    rpc_write32(SECOND+OFF+4,0xeafffffd);
    cp15_write(0xee020f10,TABLE);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    watch_ram=1;
    rpc_write32(ALIAS+OFF+8,42);
    CHECK(rpc_scalar(ALIAS+OFF,2));
    execute(CODE+OFF,1);
    CHECK(table_used[backing_page(TABLE)]);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    CHECK(watched[backing_page(TOP-4)] && !rpc_scalar(ALIAS+OFF,2));
#endif
    rpc_write8(ALIAS+OFF,2);
    CHECK(!watched[backing_page(TOP-4)]);
    execute(CODE+OFF,2);
    rpc_write32(entry,SECOND|0xc02);
    execute(CODE+OFF,3);
    execute(ALIAS+OFF,2);
}

int main(void)
{
    CHECK(rpc_ram_bytes==128*MIB && rpc_select_ram(NULL) && rpc_select_ram("128"));
    CHECK(!rpc_select_ram("192") && !rpc_select_ram("") && !rpc_select_ram("256x"));
    CHECK(!plain_memory(SECOND) && !vidc_dram(SECOND) && !descriptor(SECOND,1));
    rpc_write32(SECOND,123);
    rpc_write8(TOP-1,1);
    CHECK(!rpc_read32(SECOND) && rpc_read8(TOP-1)==0xff);
    CHECK(rpc_select_ram("256") && rpc_ram_bytes==256*MIB);
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,rpc_ram_bytes); video=calloc(1,2*MIB);
    CHECK(image && main_ram && video && !rpc_select_ram("128"));
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=1;
    arm_reset(CPUModel_SA110);
    updatemode(0x13);
    arm.reg[16]=0xd3;
    rpc_batch.trace=0; cp_count=32;
    rpc_input_reset();
    for (unsigned i=0;i<3;i++) translations[i]=6;
    CHECK(!plain_memory(TOP) && !vidc_dram(TOP) && plain_memory(TOP-1));
    CHECK(backing_page(VRAM)>backing_page(TOP-1));
    CHECK(backing_page(VRAM)==backing_page(VRAM+14*MIB));
    for (unsigned i=0;i<4;i++) {
        rpc_write32(RAM+i*64*MIB,0x100+i);
        rpc_write32(RAM+(i+1)*64*MIB-4,0x200+i);
    }
    for (unsigned i=0;i<4;i++) {
        CHECK(rpc_read32(RAM+i*64*MIB)==0x100+i);
        CHECK(rpc_read32(RAM+(i+1)*64*MIB-4)==0x200+i);
    }
    rpc_write32(VRAM+14*MIB,0xabcdef01);
    CHECK(rpc_read32(VRAM)==0xabcdef01 && rpc_read32(SECOND)==0x102);
    check_dma();
    rpc_realtime=rpc_pcm_live=1;
    check_aliases();
    puts("PASS: empty SIMM1, 256 MiB RAM, 2 MiB VRAM, video/cursor/SD0 DMA, MMU aliases and code invalidation");
    return 0;
}
