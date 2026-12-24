// SPDX-License-Identifier: GPL-2.0-only
// Synthetic indexed renderer. Deliberately alias the LDRSH destination
// and offset register. Separate the four STR sites with arithmetic so
// that no pair can be combined into STM. Three stores retire per lap.
#define main firmware_main
#include "icebird.c"
#undef main
enum {
    PX_PC=0x00119f38, PX_TEX=0x00840000, PX_A=0x02000000, PX_B=0x02600000,
    PX_WORDS=20, PX_WINDOWS=256, PX_BYTES=5*1024
};
static const uint32_t pixel_loop[PX_WORDS]={
    0xe20070ff, // AND r7,r0,#255
    0xe19370f7, // LDRSH r7,[r3,r7]
    0xe2800001, // ADD r0,r0,#1
    0xe20010ff, // AND r1,r0,#255
    0xe0884201, // ADD r4,r8,r1,LSL #4
    0xe02755e6, // EOR r5,r7,r6,ROR #11
    0xe5847000, // STR r7,[r4]
    0xe08663e5, // ADD r6,r6,r5,ROR #7
    0xe3100001, // TST r0,#1
    0x15846004, // STRNE r6,[r4,#4]
    0xe089e201, // ADD r14,r9,r1,LSL #4
    0xe027c5e5, // EOR r12,r7,r5,ROR #11
    0xe08225ec, // ADD r2,r2,r12,ROR #11
    0xe082c186, // ADD r12,r2,r6,LSL #3
    0xe022a165, // EOR r10,r2,r5,ROR #2
    0x058ec008, // STREQ r12,[r14,#8]
    0xe08bb1ea, // ADD r11,r11,r10,ROR #3
    0xe02b5907, // EOR r5,r11,r7,LSL #18
    0xe58e500c, // STR r5,[r14,#12]
    0xeaffffeb  // B loop
};
static struct pixel_state {
    ARMState cpu;
    unsigned zeros,low,high,words;
    uint8_t marks[PX_BYTES/8],dirty[PX_BYTES/1024];
    uint32_t pixels[PX_BYTES/4];
} pixel_ref[PX_WINDOWS];

static void pixel_start(unsigned mode,unsigned scalar)
{
    rpc_batch.reference=scalar;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    arm.reg[3]=PX_TEX;
    arm.reg[8]=PX_A; arm.reg[9]=PX_B;
    arm.reg[15]=(PX_PC+8)|(mode&16 ? 0 : (0x0c000000|mode));
    arm.reg[16]=0xc0|mode;
    bank_a.mask=bank_a.status=bank_b.mask=bank_f.mask=0;
    sync_lines();
    cp15_write(0xee080f17,0);
    memset(video,0xcc,PX_BYTES);
    memset(vram_dirty,0,sizeof vram_dirty);
    memset(touched,0,sizeof touched);
    vram_writes=zero_stores=byte_stores=last_store_pc=0;
    pitch_trace.enabled=0; pitch_trace.low=2*MIB;
    pitch_trace.high=pitch_trace.words=pitch_trace.bytes=0;
}

static void pixel_irq(unsigned i)
{
    bank_a.status=bank_a.mask=(i&31)<8 ? 0x20 : 0;
    sync_lines();
}

static void pixel_trial(unsigned mode)
{
    for (unsigned fast=0;fast<2;fast++) {
        pixel_start(mode,!fast);
        unsigned irqs=irq_entries,native=rpc_batch.translated;
        for (unsigned i=0;i<PX_WINDOWS;i++) {
            if (!(i&7)) pixel_irq(i);
            // Change the destination alignment after translation and
            // alternate mirrored pointers. Exercise 1 KiB boundaries.
            unsigned swap=(i>>5)&1,off=(i*17)&1023;
            arm.reg[8]=(swap ? PX_B:PX_A)+off;
            arm.reg[9]=(swap ? PX_A:PX_B)+off;
            pitch_trace.enabled=(i>>4)&1;
            unsigned long long before=steps;
            if (arm_exec()!=200 || steps-before!=200 || irq_entries!=irqs ||
                arm.event!=!!bank_a.mask || arm.mode!=mode || PC!=PX_PC ||
                current!=PX_PC+76 || last_op!=pixel_loop[19] || arm.reg[0]!=(i+1)*10 ||
                last_store_pc!=PX_PC+72 || vram_writes!=(i+1)*30 || byte_stores)
                fatal("Pixel boundary mode=%x fast=%u i=%u pc=%08x\n",mode,fast,i,PC);
            struct pixel_state now;
            memset(&now,0,sizeof now);
            memcpy(&now.cpu,&arm,sizeof arm);
            now.zeros=zero_stores;
            now.low=pitch_trace.low; now.high=pitch_trace.high; now.words=pitch_trace.words;
            memcpy(now.marks,touched,sizeof now.marks);
            memcpy(now.dirty,vram_dirty,sizeof now.dirty);
            memcpy(now.pixels,video,sizeof now.pixels);
            if (!fast) memcpy(pixel_ref+i,&now,sizeof now);
            else if (memcmp(pixel_ref+i,&now,sizeof now))
                fatal("Pixel mismatch mode=%x i=%u pc=%08x\n",mode,i,PC);
        }
        if (pitch_trace.words!=PX_WINDOWS*15 || pitch_trace.bytes || !zero_stores ||
            (!fast && rpc_batch.translated!=native)) fatal("Pixel counters or reference coverage\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        if (fast && rpc_batch.translated-native<PX_WINDOWS*60)
            fatal("Missing native pixel coverage mode=%x\n",mode);
#endif
    }
}

int main(int argc,char **argv)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=watch_ram=1;
    arm_reset(CPUModel_SA110);
    cp_count=32; rpc_batch.trace=0;
    main_ram[PX_PC>>20]=(RAM+MIB)|0xc02;
    main_ram[PX_TEX>>20]=(RAM+2*MIB)|0xc02;
    main_ram[PX_A>>20]=VRAM|0xc02;
    main_ram[PX_B>>20]=(VRAM+6*MIB)|0xc02;
    memcpy(main_ram+PX_PC/4,pixel_loop,sizeof pixel_loop);
    for (unsigned i=0;i<64;i++)
        main_ram[(2*MIB+PX_TEX%MIB)/4+i]=i*0x85e1f37bu;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
#if defined(RPC_STREAM67) && !defined(RPC_KEEP_DESKTOP)
    rpc_stream_mode(1);
#endif
    pixel_trial(USER); pixel_trial(SUPERVISOR);
    pixel_trial(16|USER); pixel_trial(16|SUPERVISOR);
    puts("PASS: 1024 paired pixel windows, LDRSH, VRAM mirrors, dirty maps, pitch and masked IRQ");
    if (argc==2 && !strcmp(argv[1],"--bench")) {
        enum { COUNT=4800000, WRITES=COUNT/PX_WORDS*3 };
        pixel_start(SUPERVISOR,0);
        for (unsigned i=0;i<32;i++) arm_exec(); // warm all four VRAM pages and both mirrors
        unsigned native=rpc_batch.translated,irqs=irq_entries;
        unsigned guards=rpc_batch.guards,empty=rpc_batch.empty_guards;
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_VRAM69) && !defined(RPC_KEEP_DESKTOP)
        unsigned writes=rpc_batch.native_vram;
#endif
        unsigned long long before=steps,start=rpc_now();
        for (unsigned i=0;i<COUNT/200;i++) {
            if (!(i&7)) pixel_irq(i);
            arm_exec();
        }
        unsigned long long elapsed=rpc_now()-start;
        uint32_t digest=0;
        for (unsigned i=0;i<15;i++) digest=digest*31+arm.reg[i];
        for (unsigned i=0;i<1024;i++) digest=digest*31+video[i];
        for (unsigned i=0;i<512;i++) digest=digest*31+touched[i];
        if (digest!=0x7cc39b42u || !elapsed || steps-before!=COUNT || irq_entries!=irqs ||
            arm.event || arm.mode!=SUPERVISOR || PC!=PX_PC || arm.reg[0]!=240320 ||
            vram_writes!=WRITES+960 || zero_stores!=3764 || last_store_pc!=PX_PC+72 || byte_stores)
            fatal("Pixel timing result mismatch digest=%08x stores=%llu event=%u\n",
                  digest,vram_writes,arm.event);
        printf("Pixels JIT guards=%u empty=%u writes=%u\n",
               rpc_batch.guards-guards,rpc_batch.empty_guards-empty,WRITES);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_VRAM69) && !defined(RPC_KEEP_DESKTOP)
        // A low guard count alone can also mean execution became scalar.
        // Require independent coverage for guest instructions and writes.
        if (rpc_batch.guards-guards>=WRITES/20 || rpc_batch.translated-native<COUNT*85/100 ||
            rpc_batch.native_vram-writes<WRITES*8/10 || rpc_batch.native_vram-writes>WRITES)
            fatal("Missing native VRAM coverage\n");
#endif
        printf("Synthetic pixels MIPS=%.2f native=%.1f%% steps=%u digest=%08x\n",
               2.0*COUNT/elapsed,100.0*(rpc_batch.translated-native)/COUNT,COUNT,digest);
    }
    free(image); free(main_ram); free(video);
    return 0;
}
