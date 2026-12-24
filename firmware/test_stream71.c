// SPDX-License-Identifier: GPL-2.0-only
// Differential test for in-chain tracked STM. The first store is at
// prefix zero. The second uses a predicate and its own committed prefix.
// Every slice exercises both, including failed predicates.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(c) do { if (!(c)) fatal("Stream STM check line %d: %s\n",__LINE__,#c); } while (0)
enum { START=0x1000, SLICES=64, SIZE=2048 };
static struct saved_stm {
    uint32_t regs[17], pixels[SIZE/4];
    uint8_t marks[SIZE/8], dirty[SIZE/1024];
    unsigned last, writes, zero, low, high, words;
} saved[SLICES];

static unsigned before_empty, after_empty, before_guard, after_guard, hits;
// Write the two instructions immediately following the STM, via a
// different VRAM mirror. The tag is valid but the executing backing
// page must never receive an in-chain store, even on a snapshot hit.
static void rewrite(unsigned mode)
{
    unsigned pc=VRAM+0x2000;
    const uint32_t body[]={
        0xe8880003, // STMIA r8,{r0,r1}
        0xe2844001, // ADD r4,r4,#1
        0xe2855001, // ADD r5,r5,#1
        0xeafffffb  // B loop
    };
    rpc_stream_mode(0);
    REQUIRE(!unsetenv("RISCPC_STREAM_STM"));
    rpc_stream_mode(1);
    REQUIRE(rpc_stream_stm);
    arm_reset(CPUModel_SA110); updatemode(mode);
    bank_a.mask=bank_b.mask=bank_f.mask=0; sync_lines();
    memcpy(video+0x2000/4,body,sizeof body);
    arm.reg[4]=arm.reg[5]=0;
    arm.reg[8]=pc+2*MIB+4;
    arm.reg[15]=(pc+8)|(mode&16 ? 0 : (0x0c000000|mode));
    arm.reg[16]=0xc0|mode;
    unsigned n=rpc_batch.native_stm, a=0, b=0;
    for (unsigned i=0;i<64;i++) {
        unsigned x=i/8+1, y=9-x;
        arm.reg[0]=0xe2844000|x;
        arm.reg[1]=0xe2855000|y;
        REQUIRE(arm_exec()==200 && PC==pc && current==pc+12);
        a+=50*x; b+=50*y;
        REQUIRE(arm.reg[4]==a && arm.reg[5]==b && rpc_batch.native_stm==n);
    }
}

static void trial(unsigned mode,uint32_t op,unsigned eligible)
{
    const uint32_t body[]={
        op,                           // STMxx r8[!],{...}
        0xe0255008,                   // EOR r5,r5,r8 (observe writeback)
        0xe1a08009,                   // MOV r8,r9
        0xe3110001,                   // TST r1,#1
        (op&0x0fffffff)|0x10000000,   // STMxxNE r8[!],{...}
        0xe2811001,                   // ADD r1,r1,#1
        0xe1a08009,                   // MOV r8,r9
        0xeafffff7                    // B loop
    };
    unsigned bytes=arm_ldm_stm_offset(op);
    memcpy(image+START/4,body,sizeof body);
    for (unsigned path=0;path<3;path++) {
        rpc_stream_mode(0);
        REQUIRE(!rpc_stream_stm);
        REQUIRE(!setenv("RISCPC_STREAM_STM",path==1 ? "0":"1",1));
        rpc_stream_mode(1);
        REQUIRE(rpc_stream_stm==(path!=1));
        rpc_batch.reference=path==0;
        arm_reset(CPUModel_SA110); updatemode(mode);
        for (unsigned n=0;n<15;n++) arm.reg[n]=n*0x308421u;
        arm.reg[15]=(START+8)|(mode&16 ? 0 : (0x0c000000|mode));
        arm.reg[16]=0xc0|mode;
        memset(video,0xcc,SIZE);
        memset(vram_dirty,0,sizeof vram_dirty);
        memset(touched,0,sizeof touched);
        vram_batches=vram_writes=zero_stores=byte_stores=last_store_pc=0;
        pitch_trace.low=2*MIB;
        pitch_trace.high=pitch_trace.words=pitch_trace.bytes=0;
        unsigned irqs=irq_entries,native=rpc_batch.native_stm;
        unsigned empty=rpc_batch.empty_guards,guards=rpc_batch.guards;
        for (unsigned i=0;i<SLICES;i++) {
            // Rotate all low address bits, all eight VRAM mirrors and
            // both ends of a 1 KiB grant. Include exact fits and crossings.
            unsigned off=(i&8 ? 1024-bytes : 32)+(i&7);
            unsigned base=VRAM+((i>>2)&7)*2*MIB+off;
            if (!(op&(1u<<23))) base+=bytes;
            if ((((op>>23)^(op>>24))&1)==0) base-=4;
            arm.reg[8]=arm.reg[9]=base;
            pitch_trace.enabled=!!(i&16);
            bank_a.status=bank_a.mask=(i&4) ? 0x20 : 0;
            bank_b.mask=bank_f.mask=0; sync_lines();
            if (!(i%17)) {
                // Invalidate a physical descriptor through another
                // alias. Rechecking its live tag must reject a direct hit.
                descriptor(VRAM+(off&~3u),0);
                REQUIRE(table_used[backing_page(VRAM+off)]);
            }
            unsigned prev=rpc_batch.native_stm;
            unsigned long long t=steps;
            REQUIRE(arm_exec()==200 && steps==t+200 && irqs==irq_entries);
            REQUIRE(PC==START && current==START+28 && last_op==body[7]);
            REQUIRE(arm.mode==mode && arm.event==!!bank_a.mask);
            REQUIRE(!byte_stores && !table_used[backing_page(VRAM+off)]);
            if (!eligible || path!=2 || (off&1020)+bytes>1024)
                REQUIRE(rpc_batch.native_stm==prev);
            struct saved_stm now={0};
            memcpy(now.regs,arm.reg,sizeof now.regs);
            memcpy(now.pixels,video,sizeof now.pixels);
            memcpy(now.marks,touched,sizeof now.marks);
            memcpy(now.dirty,vram_dirty,sizeof now.dirty);
            now.last=last_store_pc; now.writes=vram_writes; now.zero=zero_stores;
            now.low=pitch_trace.low; now.high=pitch_trace.high; now.words=pitch_trace.words;
            if (!path) memcpy(saved+i,&now,sizeof now);
            else if (memcmp(saved+i,&now,sizeof now))
                fatal("STM state mismatch mode=%x path=%u op=%08x window=%u\n",mode,path,op,i);
        }
        if (!eligible) continue;
        if (path==1) {
            before_empty+=rpc_batch.empty_guards-empty;
            before_guard+=rpc_batch.guards-guards;
        } else if (path==2) {
            unsigned count=rpc_batch.native_stm-native;
            REQUIRE(count<=vram_batches);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
            REQUIRE(count>1000);
#endif
            hits+=count;
            after_empty+=rpc_batch.empty_guards-empty;
            after_guard+=rpc_batch.guards-guards;
        }
    }
}

int main(void)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    REQUIRE(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=watch_ram=1;
    arm_reset(CPUModel_SA110); rpc_batch.trace=0; cp_count=32;
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    for (unsigned i=0;i<4;i++) {
        for (unsigned m=0;m<4;m++) {
            uint32_t op=0xe8080000|(m<<23); // all IA, IB, DA, DB modes
            trial(modes[i],op|0x7fff,1); // includes base, no writeback
            trial(modes[i],op|0x2040a7,1); // sparse list with writeback
        }
        trial(modes[i],0xe8a88003,0); // includes PC
        trial(modes[i],0xe8e80003,0); // user bank
        rewrite(modes[i]);
    }
    printf("VRAM STM native=%u guards=%u->%u empty_guard=%u->%u\n",
           hits,before_guard,after_guard,before_empty,after_empty);
    printf("VRAM STM sampled empty multi=%u of %u multi exits\n",
           rpc_stream_empty[2],rpc_stream_exits[5]);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    REQUIRE(after_empty*2<before_empty && after_guard*2<before_guard);
    REQUIRE(rpc_stream_empty[2] && rpc_stream_empty[2]<=rpc_stream_exits[5]);
    REQUIRE(!rpc_stream_empty[0] && !rpc_stream_empty[1]);
#endif
    puts("PASS: 2560 STM slices each scalar, stream control and in-chain, mirrors, span, writeback, IRQ");
    puts("PASS: 256 STM slices rewriting the next two instructions via a VRAM mirror");
    free(image);free(main_ram);free(video);
    return 0;
}
