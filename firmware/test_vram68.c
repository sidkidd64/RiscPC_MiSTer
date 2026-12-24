// SPDX-License-Identifier: GPL-2.0-only
// A direct STR[B] after a rejected grant must publish ordinary guest
// progress, including the last store PC, and leave the next fetch live.
// Alternating masked IRQs exercise both 100- and 200-step boundaries.
#define main firmware_main
#include "icebird.c"
#undef main
#define CHECK(c) do { if (!(c)) fatal("Store retirement failed at line %d: %s\n",__LINE__,#c); } while (0)
enum { EXEC=0x01000000, PIX=0x01400000, MIRROR=0x01500000, ALIAS=0x01800000,
       LAPS=128, WIDTH=13 };
struct store_state {
    ARMState cpu;
    unsigned pc,op,last,writes,bytes,zeros,low,high,words,dirty,priv;
    uint32_t pixels[512];
    uint8_t marks[256];
};
static struct store_state reference[LAPS];

static void trial(unsigned mode,unsigned kind)
{
    // Do not collapse the stores into a grouped transfer. Use a 13-word
    // body so all prefixes can be the last instruction of the slice.
    const uint32_t body[WIDTH]={
        0xe2800001, // ADD r0,r0,#1
        0xe0203001, // EOR r3,r0,r1
        0xe4883004, // STR r3,[r8],#4
        0xe3100001, // TST r0,#1
        0x15c92003, // STRBNE r2,[r9,#3]
        0xe201101f, // AND r1,r1,#31
        0xe7893101, // STR r3,[r9,r1,LSL #2]
        0xe2811001, // ADD r1,r1,#1
        0xe5688004, // STRB r8,[r8,#-4]! (source before writeback)
        0xe2822001, // ADD r2,r2,#1
        0xe7c92001, // STRB r2,[r9,r1]
        0xe0234004, // EOR r4,r3,r4
        0xe1a0f00a  // MOV pc,r10
    };
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110); updatemode(mode);
        invalidate_mappings();
        arm.reg[10]=EXEC;
        arm.reg[15]=(EXEC+8)|(mode&16 ? 0 : (0x0c000000|mode));
        arm.reg[16]=0xc0|mode;
        for (unsigned i=0;i<WIDTH;i++) rpc_write32(ALIAS+4*i,body[i]);
        memset(video,0xcc,2*MIB);
        memset(vram_dirty,0,sizeof vram_dirty);
        memset(touched,0,sizeof touched);
        vram_writes=zero_stores=byte_stores=last_store_pc=0;
        pitch_trace.enabled=1;
        pitch_trace.low=2*MIB;
        pitch_trace.high=pitch_trace.words=pitch_trace.bytes=0;
        memset(main_ram+(MIB+256)/4,0xcc,768);
        unsigned irqs=irq_entries;
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        unsigned hits[2]={0};
#endif
        for (unsigned j=0;j<LAPS;j++) {
            unsigned masked=(j/8)&1;
            bank_a.status=bank_a.mask=masked ? 0x20 : 0;
            bank_b.mask=bank_f.mask=0;
            sync_lines();
            unsigned off=kind ? 320+((j*11)&511) : 896+((j*11)&255);
            arm.reg[8]=(kind ? ALIAS : PIX)+off;
            arm.reg[9]=(kind ? ALIAS : MIRROR)+off;
            // Occasionally designate the actual VRAM backing as an MMU
            // descriptor. A mirror must reject the direct store as well.
            if (!kind && j%17==0) {
                unsigned page=backing_page(VRAM+off);
                descriptor(VRAM+(off&~3u),0);
                CHECK(table_used[page] && !rpc_vram_write(PIX+off,0,1,0));
            }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
            unsigned prev=kind ? rpc_batch.fast_alias : rpc_batch.native_vram;
#endif
            unsigned long long before=steps;
            CHECK(arm_exec()==200 && steps==before+200 && irq_entries==irqs);
            CHECK(arm.event==masked && arm.mode==mode);
            unsigned n=(j+1)*200;
            CHECK(PC==EXEC+4*(n%WIDTH) && current==EXEC+4*((n-1)%WIDTH));
            CHECK(pitch_trace.bytes==byte_stores && pitch_trace.words+byte_stores==vram_writes);
            CHECK(kind ? !vram_writes : !!vram_writes);
            struct store_state now={0};
            memcpy(&now.cpu,&arm,sizeof arm);
            now.pc=current; now.op=last_op; now.last=last_store_pc;
            now.writes=vram_writes; now.bytes=byte_stores; now.zeros=zero_stores;
            now.low=pitch_trace.low; now.high=pitch_trace.high; now.words=pitch_trace.words;
            now.dirty=vram_dirty[0]|(vram_dirty[1]<<1); now.priv=memmode;
            memcpy(now.pixels,kind ? main_ram+MIB/4 : video,sizeof now.pixels);
            memcpy(now.marks,touched,sizeof now.marks);
            if (!fast) memcpy(reference+j,&now,sizeof now);
            else CHECK(!memcmp(reference+j,&now,sizeof now));
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
            unsigned delta=(kind ? rpc_batch.fast_alias : rpc_batch.native_vram)-prev;
            if (!fast) CHECK(!delta);
            hits[masked]+=delta;
#endif
        }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        if (fast && (!hits[0] || !hits[1]))
            fatal("No checked pixel or alias store kind=%u mode=%u quiet=%u IRQ=%u\n",kind,mode,hits[0],hits[1]);
#endif
    }
}
// The only store in a slice rewrites the very next opcode through a
// writable alias. Leave it unchanged for long enough to warm up both
// translated blocks, then require the new instruction immediately.
static void self_patch(unsigned mode,unsigned byte)
{
    const uint32_t program[]={
        0xe2800001, // ADD r0,r0,#1
        0xe1a06006, // MOV r6,r6 (leave a prefix after the IRQ check)
        0xe1a07007, // MOV r7,r7
        byte ? 0xe5c92000 : 0xe5892000, // STR[B] r2,[r9]
        0xe2833001, // ADD r3,r3,#1 (changed by preceding store)
        0xe3a05060, // MOV r5,#96
        0xe2555001, // SUBS r5,r5,#1
        0x1afffffd, // BNE back to SUBS
        0xe0844003, // ADD r4,r4,r3
        0xe1a0f00a  // MOV pc,r10
    };
    rpc_batch.reference=0;
    arm_reset(CPUModel_SA110); updatemode(mode);
    invalidate_mappings();
    arm.reg[0]=arm.reg[3]=arm.reg[4]=0;
    arm.reg[9]=ALIAS+16; arm.reg[10]=EXEC;
    arm.reg[15]=(EXEC+8)|(mode&16 ? 0 : (0x0c000000|mode));
    arm.reg[16]=0xc0|mode;
    for (unsigned i=0;i<10;i++) rpc_write32(ALIAS+4*i,program[i]);
    unsigned sum=0,digest=0,irqs=irq_entries;
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    unsigned patched[2]={0};
#endif
    for (unsigned j=0;j<LAPS;j++) {
        unsigned masked=(j/32)&1,add=1+(j+8)/32;
        bank_a.status=bank_a.mask=masked ? 0x20 : 0;
        bank_b.mask=bank_f.mask=0;
        sync_lines();
        arm.reg[2]=byte ? add : 0xe2833000|add;
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        unsigned prev=rpc_batch.fast_alias;
#endif
        unsigned long long before=steps;
        CHECK(arm_exec()==200 && steps==before+200 && irq_entries==irqs);
        sum+=add; digest+=sum;
        CHECK(arm.event==masked && arm.mode==mode && PC==EXEC);
        CHECK(current==EXEC+36 && last_op==program[9] && arm.reg[0]==j+1);
        CHECK(arm.reg[3]==sum && arm.reg[4]==digest && arm.reg[5]==0);
        CHECK(main_ram[MIB/4+4]==(0xe2833000|add));
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        unsigned delta=rpc_batch.fast_alias-prev;
        CHECK(delta<=1);
        if (j%32==24) patched[masked]+=delta;
#endif
    }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    CHECK(patched[0] && patched[1]);
#endif
}
int main(void)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    CHECK(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=1;
    arm_reset(CPUModel_SA110); cp_count=32;
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    rpc_batch.trace=0; watch_ram=0;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    main_ram[EXEC>>20]=main_ram[ALIAS>>20]=(RAM+MIB)|0xc02;
    main_ram[PIX>>20]=(VRAM+6*MIB)|0xc02;
    main_ram[MIRROR>>20]=(VRAM+4*MIB)|0xc02;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_stream_mode(1);
    for (unsigned kind=0;kind<2;kind++) {
        trial(USER,kind); trial(SUPERVISOR,kind);
        trial(16|USER,kind); trial(16|SUPERVISOR,kind);
    }
    for (unsigned byte=0;byte<2;byte++) {
        self_patch(USER,byte); self_patch(SUPERVISOR,byte);
        self_patch(16|USER,byte); self_patch(16|SUPERVISOR,byte);
    }
    puts("PASS: 1024 single-store slices rewriting the next opcode via an alias");
    puts("PASS: 1024 paired STR/STRB slices, VRAM mirrors, dirty/pitch, aliases, PC, writeback and IRQ");
    free(image);free(main_ram);free(video);
    return 0;
}
