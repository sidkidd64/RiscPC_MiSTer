// SPDX-License-Identifier: GPL-2.0-only
// Differential exercise of short hot successors, including a first-word
// load guard, alias-modified instructions and ROM-to-RAM remaps.
#define main firmware_main
#include "icebird.c"
#undef main

enum { START_A=0x03800100, START_B=0x02100100, START_C=0x03900300,
       OTHER_B=0x02200100, RECORDS=0x02800000, WINDOWS=1024 };
static struct chain_state {
    uint32_t regs[17], pc, op, store;
} baseline[WINDOWS];

static void chain_trial(unsigned mode, unsigned scalar, unsigned alternate)
{
    uint32_t *data=main_ram+2*MIB/4;
    for (unsigned i=0;i<0x20000/4;++i) data[i]=i*0x725ae1d;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    for (unsigned i=0;i<15;++i) arm.reg[i]=0;
    arm.reg[1]=0x13271327;
    arm.reg[5]=RECORDS;
    arm.reg[6]=RECORDS+0x1fffc;
    arm.reg[7]=START_B;
    arm.reg[8]=START_C;
    arm.reg[9]=START_A;
    arm.reg[10]=START_A+0x100*alternate;
    if (alternate==3) {
        arm.reg[10]=START_A-0x100;
        arm.reg[11]=arm.reg[10]+0x40;
    }
    arm.reg[15]=arm.reg[10]+8;
    arm.reg[cpsr]|=0x30000000u | (mode&16 ? 0xc0 : 0x0c000000) | mode;
    rpc_batch.reference=scalar;
    unsigned before_links=rpc_batch.chains;
#if defined(RPC_HOT80) && defined(RPC_REQUIRE_NATIVE)
    unsigned before_hits=rpc_trace80.hit;
#endif
    for (unsigned j=0;j<WINDOWS;++j) {
        if (!(j%128)) {
            main_ram[START_C>>20]=((j&128) ? RAM+3*MIB : MIB)|0xc02;
            cp15_write(0xee080f17,0);
        }
        // Rewrite an instruction inside the likely successor via another VA.
        if (!(j%32)) rpc_write32(OTHER_B+4,0xe2933001+((j>>5)&7));
        // Independently rewrite the odd tail of a seven-word successor.
        if (!j || j%32==8) rpc_write32(OTHER_B+24,(j&32) ? 0xe1a0f009 : 0xe1a0f008);
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps!=before+200 || arm.mode!=mode || arm.event)
            fatal("Chain boundary mode=%x window=%u\n",mode,j);
        struct chain_state now={.pc=current,.op=last_op,
            .store=data[((arm.reg[5]-68)&0x1fffc)/4]};
        memcpy(now.regs,arm.reg,sizeof now.regs);
        if (scalar) baseline[j]=now;
        else if (memcmp(&now,baseline+j,sizeof now))
            fatal("Chain mismatch mode=%x window=%u PC/op expected=%08x/%08x got=%08x/%08x\n",
                  mode,j,baseline[j].pc,baseline[j].op,current,last_op);
    }
    if (arm.reg[4]<10000) fatal("Chain did not advance\n");
    if (scalar && rpc_batch.chains!=before_links) fatal("Scalar followed native chain\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    unsigned minimum=alternate==3 ? 70000u : alternate==2 ? 24000u : 100u;
    unsigned links=rpc_batch.chains-before_links, folded=0;
#ifdef RPC_HOT80
    // Variant 2 can now execute the same-page transfer inside the
    // body. Count executed, successful guards only, never predictions
    // at translation time or misses. Keep the cross-page tests strict.
    unsigned hits=rpc_trace80.hit-before_hits;
    if (scalar && hits) fatal("Scalar followed native trace\n");
    if (alternate==2) {
        folded=hits;
        if (!scalar) printf("Chain80 mode=%x links=%u folded=%u\n",mode,links,folded);
    }
#endif
    if (!scalar && links+folded<minimum)
        fatal("Insufficient native transitions mode=%x variant=%u links=%u folded=%u\n",
              mode,alternate,links,folded);
#endif
}

// A and B share a fetch grant. B and C have the same offset in adjacent
// grants, so their keys differ by exactly 1024. MSR at C defers translation.
// Guest stores through a second VA first make C translatable, then rewrite
// the hot target without changing its PC, its incoming link or its mapping.
static void adjacent_trial(unsigned mode, unsigned offset, unsigned scalar, unsigned call)
{
    const uint32_t a=START_B+offset, b=a+64, c=b+1024;
    const uint32_t alias=OTHER_B+offset, target=alias+(c-a);
    const uint32_t entry[]={
        0xe2800001, // ADD r0,r0,#1
        0xe3500c01, // CMP r0,#256
        0x058b8000, // STREQ r8,[r11]
        0xe3500b02, // CMP r0,#2048
        0x058b9000, // STREQ r9,[r11]
        0xe1a0f00a  // MOV pc,r10
    };
    for (unsigned i=0;i<sizeof entry/sizeof entry[0];++i) rpc_write32(alias+4*i,entry[i]);
    rpc_write32(alias+64,0xe2811001); // ADD r1,r1,#1
    rpc_write32(alias+68,0xe1a0f00c); // MOV pc,r12
    if (call) {
        rpc_write32(alias+20,0xe1a0e00f); // MOV lr,pc
        rpc_write32(alias+24,0xe1a0f00a); // MOV pc,r10
        rpc_write32(alias+68,0xe8948020); // LDMIA r4,{r5,pc}
        rpc_write32(alias+128,0x76543210);
        rpc_write32(alias+132,c|3u);
    }
    rpc_write32(target,0xe128f005);   // MSR CPSR_f,r5 (status writes stay scalar)
    rpc_write32(target+4,0xe2822001); // ADD r2,r2,#1
    rpc_write32(target+8,0xe1a0f007); // MOV pc,r7
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    for (unsigned i=0;i<15;++i) arm.reg[i]=0;
    arm.reg[4]=a+128;
    arm.reg[7]=a;
    arm.reg[8]=0xe2833001; // ADD r3,r3,#1
    arm.reg[9]=0xe2833007; // ADD r3,r3,#7
    arm.reg[10]=b;
    arm.reg[11]=target;
    arm.reg[12]=c;
    // The pinned interpreter can leave low bits in R15 after a 32-bit
    // MRC. Exercise both bits through indirect branches in native chains.
    unsigned low=(mode&16) ? ((mode&3) ? 2u : 1u) : (mode&3);
    arm.reg[15]=(a+8)|low;
    arm.reg[cpsr]|=(mode&16 ? 0xc0 : 0x0c000000) | mode;
    rpc_batch.reference=scalar;
    unsigned links=rpc_batch.chains;
#if defined(RPC_HOT80) && defined(RPC_REQUIRE_NATIVE)
    unsigned mark=rpc_trace80.hit;
#endif
    for (unsigned j=0;j<128;++j) {
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps!=before+200 || arm.mode!=mode || arm.event ||
            (arm.reg[15]&3)!=low)
            fatal("Adjacent chain boundary mode=%x window=%u\n",mode,j);
        struct chain_state now={.pc=current,.op=last_op,.store=rpc_read32(target)};
        memcpy(now.regs,arm.reg,sizeof now.regs);
        if (scalar) baseline[j]=now;
        else if (memcmp(&now,baseline+j,sizeof now))
            fatal("Adjacent chain mismatch mode=%x window=%u pc=%08x op=%08x\n",
                  mode,j,current,last_op);
        // Between both writes all three indirect successors should link.
        if (j==31) links=rpc_batch.chains;
        if (j==95 && scalar && rpc_batch.chains!=links) fatal("Scalar followed adjacent link\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        // Only A -> B can fold. Both cross-grant edges still have
        // to link. Count at most one folded transition per lap.
        unsigned folded=0;
#ifdef RPC_HOT80
        if (j==31) mark=rpc_trace80.hit;
        if (j==95) folded=rpc_trace80.hit-mark;
#endif
        if (j==95 && !scalar) {
            unsigned crossed=rpc_batch.chains-links;
            if (folded>1+64*200/(11+call) || crossed*3<2*2500 || crossed+folded<2500)
                fatal("Deferred target did not rejoin chain mode=%x links=%u folded=%u\n",
                      mode,crossed,folded);
        }
#endif
    }
    if (arm.reg[2]!=128*200/(11+call) || rpc_read32(target)!=arm.reg[9] ||
        (call && (arm.reg[5]!=0x76543210 || (arm.reg[14]&arm.r15_mask)!=a+28)))
        fatal("Adjacent chain did not complete both rewrites\n");
}

// Alternate between two targets in set zero from set 4095. Both
// successor hints must preserve negative displacements across the
// full table, and the returns travel back with a positive displacement.
// A same-page branch starts a trace. Change its destination through an
// alias after warm-up while leaving the first instruction unchanged.
static const unsigned distant_callers[]={0x02103db8,0x02107db0,0x0210bda8,0x0210fda0};
enum { LEFT=0x03803074, RIGHT=0x0380707c };
static void distant_trial(unsigned mode, unsigned caller, unsigned scalar)
{
    const unsigned alias=caller+OTHER_B-START_B;
    rpc_write32(alias,0xea000000);    // B word 2
    rpc_write32(alias+4,0xe2866001);  // ADD r6,r6,#1 (never executed)
    rpc_write32(alias+8,0xe2800001);  // ADD r0,r0,#1
    rpc_write32(alias+12,0xe3100001); // TST r0,#1
    rpc_write32(alias+16,0x01a0f007); // MOVEQ pc,r7
    rpc_write32(alias+20,0xe1a0f008); // MOV pc,r8
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    for (unsigned i=0;i<15;++i) arm.reg[i]=0;
    arm.reg[7]=LEFT;
    arm.reg[8]=RIGHT;
    arm.reg[10]=caller;
    arm.reg[15]=caller+8;
    arm.reg[cpsr]|=(mode&16 ? 0xc0 : 0x0c000000) | mode;
    rpc_batch.reference=scalar;
    unsigned links=rpc_batch.chains;
    for (unsigned j=0;j<256;++j) {
        if (j==80 || j==160) rpc_write32(alias+8,j==80 ? 0xe2800003 : 0xe2800005);
        if (arm_exec()!=200 || arm.mode!=mode || arm.event)
            fatal("Distant chain boundary mode=%x window=%u\n",mode,j);
        struct chain_state now={.pc=current,.op=last_op};
        memcpy(now.regs,arm.reg,sizeof now.regs);
        if (scalar) baseline[j]=now;
        else if (memcmp(&now,baseline+j,sizeof now))
            fatal("Distant chain mismatch mode=%x window=%u pc=%08x op=%08x\n",
                  mode,j,current,last_op);
    }
    if (arm.reg[6] || arm.reg[1]<3500 || arm.reg[2]<3500 || arm.reg[0]<23000)
        fatal("Distant chain failed to exercise both targets and alias writes\n");
    if (scalar && rpc_batch.chains!=links) fatal("Scalar followed distant link\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!scalar && rpc_batch.chains-links<11000)
        fatal("Insufficient distant links mode=%x links=%u\n",mode,rpc_batch.chains-links);
#endif
}

int main(void)
{
    const uint32_t a[]={
        0xe0800001, // ADD r0,r0,r1
        0xe0222060, // EOR r2,r2,r0,RRX
        0xe3140001, // TST r4,#1
        0x0a000000, // BEQ word 5
        0xe0822001, // ADD r2,r2,r1
        0xe2844001, // ADD r4,r4,#1
        0xe1a0f007  // MOV pc,r7
    }, b[]={
        0xe5953000, // LDR r3,[r5] across 1 KiB grants
        0xe2933001, // ADDS r3,r3,#1 (also modified)
        0xe5853000, // STR r3,[r5]
        0xe2855044, // ADD r5,r5,#68
        0xe0055006, // AND r5,r5,r6
        0xe0a00001, // ADC r0,r0,r1
        0xe1a0f008  // MOV pc,r8
    }, c[]={
        0xe2522001, // SUBS r2,r2,#1
        0xe0811003, // ADD r1,r1,r3
        0xe1a0f009  // MOV pc,r9
    }, forked[]={
        // A taken forward branch skips three instructions and rejoins
        // before a predicated ADD. A later branch alternates between
        // two different successors on every trip around the loop.
        0xe2844001, // ADD r4,r4,#1
        0xe3140001, // TST r4,#1
        0x0a000002, // BEQ word 6
        0xe0900001, // ADDS r0,r0,r1
        0x20922001, // ADDSCS r2,r2,r1
        0xe0277002, // EOR r7,r7,r2
        0x20811001, // ADDCS r1,r1,r1
        0xe0a33002, // ADC r3,r3,r2
        0xe3140001, // TST r4,#1
        0x0a000004, // BEQ word 15
        0xe023300f, // EOR r3,r3,pc
        0xeafffff3, // B word 0
        [15]=0xe0433002,
        0xeaffffee  // B word 0
    };
    image=calloc(1,ROM_WINDOW);
    main_ram=calloc(1,128*MIB);
    video=calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=1;
    arm_reset(CPUModel_SA110);
    rpc_batch.trace=0;
#ifdef RPC_HOT80
    rpc_profile80=1;
#endif
    cp_count=32;
    main_ram[START_A>>20]=0xc02;
    main_ram[START_B>>20]=main_ram[OTHER_B>>20]=(RAM+MIB)|0xc02;
    main_ram[RECORDS>>20]=(RAM+2*MIB)|0xc02;
    // One indirect dispatch, four return targets in different 1 KiB
    // grants but the very same four-way set. Two successor hints cannot
    // predict this cycle. Check exact state against scalar every window
    // and require both legs to stay in the native chain after warm-up.
    image[0]=0xe2844001; // ADD r4,r4,#1
    image[1]=0xe204c003; // AND r12,r4,#3
    image[2]=0xe79bf10c; // LDR pc,[r11,r12,LSL #2]
    for (unsigned i=0;i<4;i++) {
        unsigned off=0x1a80+0x4008*i;
        image[0x40/4+i]=START_A-0x100+off;
        image[off/4]=0xe2800001+i; // ADD r0,r0,#(i+1)
        image[off/4+1]=0xe1a0f00a; // MOV pc,r10
    }
    memcpy(image+0x100/4,a,sizeof a);
    memcpy(image+0x200/4,forked,sizeof forked);
    // Same predicates with indirect returns. The direct variant can now
    // execute entire laps inside one trace. Require the original 24,000
    // native transitions in this variant, including executed hot edges.
    memcpy(image+0x300/4,forked,sizeof forked);
    image[0x300/4+11]=image[0x300/4+16]=0xe1a0f00a; // MOV pc,r10
    memcpy(image+(MIB+0x300)/4,c,sizeof c);
    memcpy(main_ram+(MIB+0x100)/4,b,sizeof b);
    memcpy(main_ram+(3*MIB+0x300)/4,c,sizeof c);
    main_ram[(3*MIB+0x300)/4]=0xe2522002; // different physical instruction
    image[(LEFT%MIB)/4]=0xe2811001;
    image[(RIGHT%MIB)/4]=0xe2822001;
    image[(LEFT%MIB)/4+1]=image[(RIGHT%MIB)/4+1]=0xe1a0f00a;
    watch_ram=1;
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;++i) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    const unsigned modes[]={USER,SUPERVISOR,0x10|USER,0x10|SUPERVISOR};
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    for (unsigned i=0;i<4;++i)
        for (unsigned j=0;j<4;++j) {
            chain_trial(modes[i],1,j);
            chain_trial(modes[i],0,j);
        }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!rpc_batch.quiet) fatal("No 200-instruction windows\n");
#endif
    printf("PASS: %u paired dispatch windows, alternating and four-way successors, late guards, alias and ROM remaps, chains=%u quiet=%u\n",
           16*WINDOWS,rpc_batch.chains,rpc_batch.quiet);
    for (unsigned call=0;call<2;++call)
        for (unsigned i=0;i<4;++i) {
            unsigned offset=0x10000+i*0x2000+call*0x10000;
            adjacent_trial(modes[i],offset,1,call);
            adjacent_trial(modes[i],offset,0,call);
        }
    puts("PASS: 1024 paired windows, same and adjacent grants, deferred MSR, hot rewrites, indirect calls and pair returns");
    for (unsigned i=0;i<4;i++) {
        distant_trial(modes[i],distant_callers[i],1);
        distant_trial(modes[i],distant_callers[i],0);
    }
    puts("PASS: 1024 paired windows, opposite-end successor slots and trace rewrites");
    free(image); free(main_ram); free(video);
    return 0;
}
