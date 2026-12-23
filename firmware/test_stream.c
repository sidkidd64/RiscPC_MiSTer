// SPDX-License-Identifier: GPL-2.0-only
// Synthetic SA-110 workload. No original program data. Mix a signed
// waveform and an unsigned byte channel. Alternate between masked and
// quiet IRQ lines. Fill a RAM ring and draw into a mirrored VRAM page.
#define main firmware_main
#include "icebird.c"
#undef main
enum {
    STR_PC=0x19f00, STR_ALIAS=0x01100000, STR_RING=0x19c80,
    STR_SRC=0x00504000, STR_PIX=0x02c00000,
    STR_LAP=23, STR_WINDOWS=16*STR_LAP,
    STR_HEAD=STR_PC+2048, STR_BODY=STR_HEAD+1024, STR_TIMED_LAP=25
};
static const uint32_t stream_program[STR_LAP]={
    0xe2800001,0xe20010ff, // ADD phase,#1 and AND index,#255
    0xe19820f1,0xe7d93001, // LDRSH r2,[r8,r1] and LDRB r3,[r9,r1]
    0xe2433080,            // SUB r3,r3,#128
    0xe0244692,0xe0255792, // MLA r4,r2,r6,r4 and MLA r5,r2,r7,r5
    0xe0844203,0xe0455283, // ADD r4,r4,r3,LSL #4 and SUB r5,r5,r3,LSL #5
    0xe1a02424,0xe0223445, // MOV r2,r4,LSR #8 and EOR r3,r2,r5,ASR #8
    0xe200101f,0xe3100001, // AND r1,r0,#31 and TST r0,#1
    0x178a3101,            // STRNE r3,[r10,r1,LSL #2] to RAM via alias
    0xe2001078,0xe08bc101, // AND r1,r0,#120 and ADD r12,r11,r1,LSL #2
    0xe3100007,0x088c003c, // TST r0,#7 and STMIAEQ r12,{r2-r5}
    0xe310001f,0x058c3010, // TST r0,#31 and STREQ r3,[r12,#16]
    0xe02ee5e3,0xe084454e, // EOR r14,r14,r3,ROR #11 and ADD r4,r4,r14,ASR #10
    0xeaffffe8             // B loop
};

static struct stream_sample {
    ARMState cpu;
    uint32_t pc,op,last,stores,ring[32],pixels[128];
} stream_ref[STR_WINDOWS];

// Keep the first eight operations in the ring's physical page, but store
// from another code page. A native store to its *own* page would always
// exit for a live decode regardless of the watch on the ring. The split
// loop has 25 instructions, 8 laps and exactly 7 ring stores per slice.
static void stream_split(void)
{
    uint32_t *head=main_ram+(MIB+STR_HEAD)/4;
    uint32_t *body=main_ram+(MIB+STR_BODY)/4;
    memcpy(head,stream_program,8*4);
    head[8]=0xea0000f6; // B body
    memcpy(body,stream_program+8,14*4);
    body[4]=0xe3100007; // TST r0,#7
    body[14]=0xe02ee004; // EOR r14,r14,r4
    body[15]=0xeafffeef; // B head
}

// Exercise the code watch even on hosts without an A32 emitter. Start
// with a hot writable alias and count direct grant misses separately
// from JIT exits. A single retry follows verified linear snapshots.
static void stream_grants(void)
{
    enum { PAGE=0x19c00, ADDR=STR_ALIAS+PAGE+64, SLICES=10000 };
    const uint32_t *base=main_ram+(MIB+PAGE)/4;
    const unsigned long long saved=rpc_batch.completed;
    for (unsigned rate=2;rate<=7;rate++) {
        struct rpc_watch w={0};
        const uint32_t *trusted=NULL;
        rpc_write32(ADDR,0);
        rpc_write32(ADDR,0);
        if (!rpc_scalar(ADDR,2)) fatal("Stream warm grant\n");
        rpc_watch_linear(&w,base,&trusted);
        if (trusted!=base) fatal("Stream missing watch\n");
#ifdef RPC_NATIVE_CONTROL
        rpc_watch_regions(&w,rpc_watch_bit(STR_PC)|rpc_watch_bit(STR_PC+32)|
                             rpc_watch_bit(STR_PC+64));
#endif
        unsigned misses=0,retries=rpc_batch.rearmed,stores=0;
        for (unsigned i=0;i<SLICES;i++) {
            for (unsigned j=0;j<rate;j++) {
                if (!trusted) {
                    if (memcmp(base+(STR_PC-PAGE)/4,stream_program,sizeof stream_program))
                        fatal("Stream code changed\n");
                    rpc_confirm_linear(&w,base,&trusted);
                }
                unsigned dest=ADDR+4*j;
                misses+=!rpc_scalar(dest,2);
                rpc_write32(dest,++stores);
                if (base[16+j]!=stores) fatal("Stream alias mismatch\n");
            }
            rpc_batch.completed+=200;
        }
        printf("Stream grants rate=%u misses=%u/%u rearmed=%u\n",
               rate,misses,stores,rpc_batch.rearmed-retries);
#ifdef RPC_STREAM67
        if (misses>32) fatal("Stream grant regression\n");
#endif
        rpc_unlink(&w);
    }
    rpc_batch.completed=saved;
}

// Layout 0 shares a page, layout 1 isolates the ring, collides the
// source grants and crosses a VRAM quarter. Layout 2 uses the split loop.
static void stream_prepare(unsigned mode,unsigned layout,unsigned scalar)
{
    unsigned apart=layout==1;
    rpc_batch.reference=scalar;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    for (unsigned r=0;r<15;r++) arm.reg[r]=0;
    arm.reg[6]=37; arm.reg[7]=(uint32_t)-29;
    arm.reg[8]=STR_SRC;
    arm.reg[9]=STR_SRC+(apart ? 0x41000 : 1024);
    arm.reg[10]=STR_ALIAS+STR_RING+1024*layout;
    arm.reg[11]=STR_PIX+(apart ? 1016 : 0);
    arm.reg[15]=((layout==2 ? STR_HEAD : STR_PC)+8)|0x0c000000|mode;
    arm.reg[16]=0xc0|mode;
    bank_a.mask=bank_a.status=bank_b.mask=bank_f.mask=0;
    sync_lines();
    cp15_write(0xee080f17,0);
    for (unsigned i=0;i<64;i++) {
        unsigned off=(2*MIB+STR_SRC%MIB)/4+i;
        main_ram[off]=0x80007fffu*(i+1);
        main_ram[off+(apart ? 0x41000 : 1024)/4]=0x617c4905u*(i+5);
    }
    memset(main_ram+(MIB+STR_RING+1024*layout)/4,0,128);
    memset(video,0,2048);
    last_store_pc=0;
    vram_writes=0;
}

static void stream_irq(unsigned i)
{
    bank_a.status=bank_a.mask=(i&31)<8 ? 0x20 : 0;
    sync_lines();
}

static void stream_trial(unsigned mode,unsigned layout)
{
    unsigned split=layout==2,windows=split ? 64 : STR_WINDOWS;
    unsigned apart=layout==1;
    for (unsigned fast=0;fast<2;fast++) {
        stream_prepare(mode,layout,!fast);
        unsigned irqs=irq_entries,native=rpc_batch.translated;
        for (unsigned i=0;i<windows;i++) {
            if (!(i&7)) stream_irq(i);
            unsigned long long before=steps;
            unsigned n=(i+1)*200;
            unsigned pc=split ? STR_HEAD : STR_PC+4*(n%STR_LAP);
            unsigned last=split ? STR_BODY+60 : STR_PC+4*((n-1)%STR_LAP);
            if (arm_exec()!=200 || steps-before!=200 || irq_entries!=irqs ||
                arm.event!=!!bank_a.mask || arm.mode!=mode || PC!=pc || current!=last)
                fatal("Stream boundary mode=%x fast=%u i=%u pc=%08x\n",mode,fast,i,PC);
            struct stream_sample now;
            memset(&now,0,sizeof now);
            memcpy(&now.cpu,&arm,sizeof arm);
            now.pc=current; now.op=last_op; now.stores=vram_writes; now.last=last_store_pc;
            memcpy(now.ring,main_ram+(MIB+STR_RING+1024*layout)/4,sizeof now.ring);
            memcpy(now.pixels,video+(apart ? 1016/4 : 0),sizeof now.pixels);
            if (!fast) memcpy(stream_ref+i,&now,sizeof now);
            else if (memcmp(stream_ref+i,&now,sizeof now))
                fatal("Stream mismatch mode=%x layout=%u i=%u pc=%08x\n",mode,layout,i,PC);
        }
        if (arm.reg[0]!=(split ? 512 : 3200) || vram_writes!=(split ? 272 : 1700) ||
            (!fast && rpc_batch.translated!=native))
            fatal("Stream count or scalar coverage\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        if (fast && rpc_batch.translated-native<windows*60)
            fatal("Missing native stream mode=%x layout=%u\n",mode,layout);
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
    main_ram[0]=main_ram[STR_ALIAS>>20]=(RAM+MIB)|0xc02;
    main_ram[STR_SRC>>20]=(RAM+2*MIB)|0xc02;
    main_ram[STR_PIX>>20]=(VRAM+2*MIB)|0xc02;
    memcpy(main_ram+(MIB+STR_PC)/4,stream_program,sizeof stream_program);
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    stream_split();
    stream_grants();
#if defined(RPC_STREAM67) && !defined(RPC_KEEP_DESKTOP)
    rpc_stream_mode(1);
#endif
    for (unsigned layout=0;layout<3;layout++) {
        stream_trial(USER,layout);
        stream_trial(SUPERVISOR,layout);
    }
    puts("PASS: 1600 paired stream windows, signed mix, aliased code page, VRAM and masked IRQ");
    if (argc==2 && !strcmp(argv[1],"--bench")) {
        enum { COUNT=4600000 };
        stream_prepare(SUPERVISOR,2,0);
        for (unsigned i=0;i<STR_TIMED_LAP;i++) arm_exec(); // 200 guest laps
        unsigned native=rpc_batch.translated,irqs=irq_entries;
        unsigned guards=rpc_batch.guards,empty=rpc_batch.empty_guards,revoked=rpc_batch.unwatch;
        unsigned long long before=steps,start=rpc_now();
        for (unsigned i=0;i<COUNT/200;i++) {
            if (!(i&7)) stream_irq(i);
            arm_exec();
        }
        unsigned long long elapsed=rpc_now()-start;
        uint32_t digest=0;
        for (unsigned i=0;i<17;i++) digest=digest*31+arm.reg[i];
        for (unsigned i=0;i<32;i++) digest=digest*31+main_ram[(MIB+STR_RING+2048)/4+i];
        for (unsigned i=0;i<128;i++) digest=digest*31+video[i];
        if (digest!=0x4d2b147bu || !elapsed || steps-before!=COUNT || irq_entries!=irqs ||
            arm.event || arm.mode!=SUPERVISOR || PC!=STR_HEAD ||
            arm.reg[0]!=184200 || vram_writes!=97856)
            fatal("Stream timing result mismatch digest=%08x stores=%llu event=%u\n",digest,vram_writes,arm.event);
        printf("Stream JIT guards=%u empty=%u revoked=%u ring_stores=%u\n",
               rpc_batch.guards-guards,rpc_batch.empty_guards-empty,rpc_batch.unwatch-revoked,7*(COUNT/200));
        printf("Synthetic stream MIPS=%.2f native=%.1f%% steps=%u digest=%08x\n",
               2.0*COUNT/elapsed,100.0*(rpc_batch.translated-native)/COUNT,COUNT,digest);
    }
    free(image); free(main_ram); free(video);
    return 0;
}
