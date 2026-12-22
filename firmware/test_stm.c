// SPDX-License-Identifier: GPL-2.0-only
// Stress both decoded stores and the RPCEmu fallback. Do not elide the
// physical dirty map, touched-byte counters, pitch or last store PC.
#define main firmware_main
#include "icebird.c"
#undef main
#define CHECK(x) do { if (!(x)) fatal("STM check failed line %d\n",__LINE__); } while (0)
static struct {
    uint32_t regs[17], pixels[2*MIB/4], low, high;
    unsigned long long zeros;
    uint8_t bytes[sizeof touched], dirty[sizeof vram_dirty];
} saved;
static void trial(int ref,unsigned n,unsigned offset,unsigned db)
{
    rpc_batch.reference=ref;
    arm_reset(CPUModel_SA110);
    invalidate_mappings();
    memset(video,0xcc,2*MIB);
    memset(vram_dirty,0,sizeof vram_dirty);
    memset(touched,0,sizeof touched);
    vram_batches=vram_writes=zero_stores=0;
    pitch_trace.enabled=1;
    pitch_trace.low=2*MIB;
    pitch_trace.high=pitch_trace.words=0;
    image[256]=(db ? 0xe9200000 : 0xe8a00000)|((1u<<(n+1))-2); // STM R0!,{R1-Rn}
    image[257]=0xe2811001;
    image[258]=0xeafffffc;
    rpc_batch.trace=0;
    arm.reg[15]=0x0c00040b;
    arm.reg[0]=VRAM+2*MIB+offset;
    for (unsigned j=1;j<=n;j++) arm.reg[j]=(j&1) ? 0 : j*0x1234;
    for (unsigned j=0;j<20;j++) CHECK(arm_exec()==200);
    CHECK(arm.reg[0]==VRAM+2*MIB+offset+(db ? -4 : 4)*n*1334);
    CHECK(vram_writes==n*1334 && pitch_trace.words==vram_writes && last_store_pc==0x400);
    CHECK(ref ? vram_batches==0 : vram_batches>1000);
    if (ref) {
        memcpy(saved.regs,arm.reg,sizeof saved.regs);
        memcpy(saved.pixels,video,sizeof saved.pixels);
        memcpy(saved.dirty,vram_dirty,sizeof vram_dirty);
        memcpy(saved.bytes,touched,sizeof touched);
        saved.zeros=zero_stores;
        saved.low=pitch_trace.low;
        saved.high=pitch_trace.high;
    } else {
        CHECK(!memcmp(saved.regs,arm.reg,sizeof saved.regs));
        CHECK(!memcmp(saved.pixels,video,sizeof saved.pixels));
        CHECK(!memcmp(saved.dirty,vram_dirty,sizeof vram_dirty));
        CHECK(!memcmp(saved.bytes,touched,sizeof touched));
        CHECK(saved.zeros==zero_stores && saved.low==pitch_trace.low && saved.high==pitch_trace.high);
    }
}
static void singles(int ref)
{
    rpc_batch.reference=ref;
    arm_reset(CPUModel_SA110);
    invalidate_mappings();
    memset(video,0xcc,2*MIB);
    memset(vram_dirty,0,sizeof vram_dirty);
    memset(touched,0,sizeof touched);
    byte_stores=vram_writes=zero_stores=0;
    pitch_trace.low=2*MIB;
    pitch_trace.high=pitch_trace.words=pitch_trace.bytes=0;
    const uint32_t program[]={
        0xe5801000, // STR r1,[r0]
        0xe5c01004, // STRB r1,[r0,#4]
        0xe4801008, // STR r1,[r0],#8
        0xe7c01002, // STRB r1,[r0,r2]
        0xe2811001, // ADD r1,r1,#1
        0xeafffff9
    };
    memcpy(image+256,program,sizeof program);
    arm.reg[15]=0x0c00040b;
    arm.reg[0]=VRAM+2*MIB-13;
    arm.reg[2]=6;
    arm.reg[1]=0xfffffff0;
    for (unsigned j=0;j<30;j++) CHECK(arm_exec()==200);
    CHECK(vram_writes==4000 && byte_stores==2000 && last_store_pc==0x40c);
    CHECK(pitch_trace.words==2000 && pitch_trace.bytes==2000 && zero_stores==10);
    if (ref) {
        memcpy(saved.pixels,video,sizeof saved.pixels);
        memcpy(saved.dirty,vram_dirty,sizeof vram_dirty);
        memcpy(saved.bytes,touched,sizeof touched);
        memcpy(saved.regs,arm.reg,sizeof saved.regs);
    } else {
        CHECK(!memcmp(saved.regs,arm.reg,sizeof saved.regs));
        CHECK(!memcmp(saved.pixels,video,sizeof saved.pixels));
        CHECK(!memcmp(saved.dirty,vram_dirty,sizeof saved.dirty));
        CHECK(!memcmp(saved.bytes,touched,sizeof saved.bytes));
    }
}
int main(void)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    CHECK(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=1;
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    for (unsigned n=1;n<=14;n++) for (unsigned d=0;d<2;d++)
        for (unsigned align=0;align<8;align+=3) {
            trial(1,n,1016+align,d);
            trial(0,n,1016+align,d);
        }
    singles(1); singles(0);
    // A VRAM page used by the MMU must invalidate all aliases on write.
    uint32_t mirror=VRAM+2*MIB;
    rpc_write32(mirror,0x42);
    CHECK(!rpc_multiple(0xe8800003,mirror+1020,0));
    CHECK(!rpc_multiple(0xe8c00003,mirror,0));
    CHECK(!rpc_multiple(0xe8808001,mirror,0));
    mem_set_privilege(0);
    CHECK(!rpc_multiple(0xe8800003,mirror,0));
    mem_set_privilege(1);
    CHECK(descriptor(VRAM,0)==0x42);
    CHECK(!rpc_multiple(0xe8800003,mirror,0));
    CHECK(!rpc_vram_write(mirror,0,1,0x84));
    CHECK(rpc_read32(VRAM)==0x42 && rpc_scalar(VRAM,1));
    arm_store_multiple(0xe8800003,mirror,0);
    CHECK(!rpc_scalar(VRAM,1) && !table_used[backing_page(VRAM)] && video[0]==arm.reg[0] && video[1]==arm.reg[1]);
    puts("PASS: 84 VRAM STM loops plus 4000 word/byte stores vs reference, dirty bytes, pitch, mirror and L2 guards");
    free(image);free(main_ram);free(video);
}
