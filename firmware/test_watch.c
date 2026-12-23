// SPDX-License-Identifier: GPL-2.0-only
// No ROM or drive required. A mutable 1 KiB physical page is both mapped
// at multiple VAs and remapped beneath already linked code.
#define main firmware_main
#include "icebird.c"
#undef main

enum { CODE=0x01000000, ALIAS=0x01400000, OTHER=0x01800000,
       RAM_A=RAM+MIB, RAM_B=RAM+2*MIB, ENTRY=0x300, LAST=0x3fc };
#define CHECK(c) do { if (!(c)) fatal("Code watch failed at %d: %s\n",__LINE__,#c); } while (0)
static void run_page(unsigned va, unsigned delta, unsigned repeats)
{
    arm.reg[15]=(arm.reg[15]&~arm.r15_mask)|(va+ENTRY+8);
    arm.reg[0]=0;
    for (unsigned j=0;j<repeats;j++) {
        unsigned long long before=steps;
        CHECK(arm_exec()==200 && steps==before+200 && !arm.event);
        CHECK(arm.reg[0]==(j+1)*50*delta);
        CHECK(PC==va+ENTRY && current==va+LAST && last_op==0xeaffffbf);
    }
}
// A conditional skip over BL must not rejoin the callee by logical index.
// Enter from another fetch grant. After warming up, patch only the remote
// target through an alias, keeping the prefix and all its opcodes intact.
static void trace_alias(unsigned mode)
{
    const uint32_t program[]={
        0xe2800001, // ADD r0,r0,#1
        0xe3100001, // TST r0,#1
        0x0a000002, // BEQ word 6
        0xeb00000b, // BL word 16, LR points to word 4
        0xe025500e, // EOR r5,r5,lr
        0xe0a88000, // ADC r8,r8,r0
        0xe024400f, // EOR r4,r4,pc
        0xe1a0f009, // MOV pc,r9
        [16]=0xe2833001, // ADD r3,r3,#1 (changed via ALIAS)
        0xe022200e, // EOR r2,r2,lr
        0xe0811003, // ADD r1,r1,r3 (logical slot 6 after BL)
        0xe5976000, // LDR r6,[r7], unaligned, occasional grant miss
        0xe1a0f00e  // MOV pc,lr
    };
    struct { uint32_t regs[17],pc,op; } ref[128];
    for (unsigned run=0;run<2;++run) {
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned i=0;i<15;++i) arm.reg[i]=0;
        arm.reg[7]=OTHER+0x1071;
        arm.reg[9]=OTHER+0xc00;
        arm.reg[11]=OTHER+0x800;
        arm.reg[15]=arm.reg[9]+8;
        arm.reg[cpsr]|=(mode&16 ? 0xc0 : 0x0c000000)|mode;
        rpc_batch.reference=!run;
        for (unsigned i=0;i<sizeof program/4;++i) rpc_write32(ALIAS+0x800+4*i,program[i]);
        rpc_write32(ALIAS+0xc00,0xe1a0f00b); // MOV pc,r11
        rpc_write32(ALIAS+0x1070,0x76543210);
        for (unsigned j=0;j<128;++j) {
            if (j==64) {
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
                if (run) CHECK(watched[(MIB+0x800)>>10]);
#endif
                rpc_write8(ALIAS+0x840,7);
                CHECK(!watched[(MIB+0x800)>>10]);
            }
            if (!(j%7)) rpc_entry(arm.reg[7],1)->tag=0;
            CHECK(arm_exec()==200 && !arm.event && arm.mode==mode);
            if (!run) {
                memcpy(ref[j].regs,arm.reg,sizeof ref[j].regs);
                ref[j].pc=current; ref[j].op=last_op;
            } else {
                CHECK(ref[j].pc==current && ref[j].op==last_op);
                CHECK(!memcmp(ref[j].regs,arm.reg,sizeof ref[j].regs));
            }
        }
        CHECK(arm.reg[3]>5000 && arm.reg[6]==0x10765432);
    }
}

// Exercise the watch list itself on every host. A physical remap loses
// eligibility even if the bytes match. A RAM page newly used as a table
// must be rejected when the retry falls due.
static void retry_limits(void)
{
    enum { OFF=0x5000, PAGE=(MIB+OFF)>>10 };
    const uint32_t *a=main_ram+(MIB+OFF)/4, *trusted=NULL;
    struct rpc_watch w={0};
    unsigned before=rpc_batch.rearmed;
    rpc_watch_linear(&w,video,&trusted);
    CHECK(!trusted && !w.retry);
    watch_ram=0;
    rpc_watch_linear(&w,a,&trusted);
    CHECK(!trusted && !w.retry);
    watch_ram=1;
    for (unsigned test=0;test<3;test++) {
        rpc_watch_linear(&w,a,&trusted);
        CHECK(trusted==a && watched[PAGE]==&w);
        rpc_write32(ALIAS+OFF+256,1);
        CHECK(!trusted && !watched[PAGE]);
        if (!test) rpc_confirm_linear(&w,a+MIB/4,&trusted);
        for (unsigned i=1;i<RPC_REARM_HITS;i++) rpc_confirm_linear(&w,a,&trusted);
        CHECK(!trusted && !watched[PAGE]);
        if (test==1) table_used[PAGE]=1;
        rpc_confirm_linear(&w,a,&trusted);
        table_used[PAGE]=0;
        if (test==2) {
            CHECK(trusted==a && watched[PAGE]==&w);
            rpc_write8(OTHER+OFF+257,2);
        }
        for (unsigned i=0;i<RPC_REARM_HITS;i++) rpc_confirm_linear(&w,a,&trusted);
        CHECK(!trusted && !watched[PAGE]);
    }
    CHECK(rpc_batch.rearmed==before+1);
}

// Check every byte within the grant, including unaligned word stores,
// partial list removals and a remapped page table. Exercise on all hosts.
static void watch_regions(void)
{
    enum { OFF=0x7400, PAGE=(MIB+OFF)>>10 };
    const uint32_t *a=main_ram+(MIB+OFF)/4;
    for (unsigned off=0;off<1024;++off) {
        struct rpc_watch w[3]={0};
        const uint32_t *trusted[3]={0};
        const unsigned masks[]={1u,1u<<15,1u<<31};
        for (unsigned i=0;i<3;i++) {
            rpc_watch_linear(w+i,a,&trusted[i]);
            CHECK(trusted[i]==a);
            rpc_watch_regions(w+i,masks[i]);
        }
        rpc_unlink(w+1);
        unsigned kept=rpc_batch.watch_kept;
        if (off&1) rpc_write8(OTHER+OFF+off,off);
        else rpc_write32(ALIAS+OFF+off,off);
        if (off<32 || (off>=480 && off<512) || off>=992) {
            CHECK(!watched[PAGE] && !trusted[0] && !trusted[2]);
            CHECK(kept==rpc_batch.watch_kept);
        } else {
            CHECK(watched[PAGE]==w+2 && trusted[0]==a && trusted[2]==a);
            CHECK(kept+1==rpc_batch.watch_kept);
            CHECK(!rpc_scalar(ALIAS+OFF,2) && !rpc_scalar(OTHER+OFF,2));
            rpc_unlink(w+2);
            CHECK(watched[PAGE]==w && w->covered==1);
            if (off&2) table_used[PAGE]=1;
            rpc_write8(ALIAS+OFF+((off&2) ? 1023 : 31),1);
            CHECK(!watched[PAGE] && !trusted[0] && !table_used[PAGE]);
        }
    }

    struct rpc_watch w={0};
    const uint32_t *trusted=NULL;
    rpc_watch_linear(&w,a,&trusted);
    CHECK(trusted==a);
    rpc_watch_regions(&w,1);
    for (unsigned i=0;i<8;i++) {
        rpc_write32(ALIAS+OFF+32,i);
        CHECK(!!trusted==(i<7));
    }
    for (unsigned i=0;i<RPC_REARM_HITS;i++) rpc_confirm_linear(&w,a,&trusted);
    CHECK(trusted==a && w.covered==1);
    for (unsigned i=0;i<64;i++) {
        rpc_batch.completed+=200;
        rpc_write8(OTHER+OFF+32,i);
        CHECK(trusted==a && !rpc_scalar(OTHER+OFF,2));
    }
    rpc_write8(OTHER+OFF+1,0);
    CHECK(!watched[PAGE] && !trusted);
    puts("PASS: 1024 watch offsets, mixed code/data, aliases, streaming limit and rearm");
}

// Exercise the write limit across slices and the low 32-bit step wrap.
// Each disjoint store adds one outstanding write. One expires per slice.
static void watch_stream(void)
{
    enum { OFF=0x7800, PAGE=(MIB+OFF)>>10 };
    const uint32_t *a=main_ram+(MIB+OFF)/4;
    unsigned long long saved=rpc_batch.completed;
    for (unsigned rate=2;rate<=7;rate++) {
        struct rpc_watch w={0};
        const uint32_t *trusted=NULL;
        rpc_batch.completed=(UINT32_MAX/200u-8)*200u;
        rpc_watch_linear(&w,a,&trusted);
        CHECK(trusted==a);
        rpc_watch_regions(&w,1);
        for (unsigned i=0;i<7;i++) rpc_write8(OTHER+OFF+32,i);
        CHECK(trusted==a);
        rpc_batch.completed+=8*200; // idle long enough to clear the burst
        unsigned kept=rpc_batch.watch_kept;
        for (unsigned i=0;i<16;i++) {
            if (i && !(i%rate)) rpc_batch.completed+=200;
            unsigned outstanding=i+1-i/rate;
            rpc_write32((i&1 ? ALIAS : OTHER)+OFF+32,i);
            CHECK(a[8]==i);
            if (outstanding==8) {
                CHECK(!trusted && !watched[PAGE] && rpc_batch.watch_kept==kept+i);
                break;
            }
            CHECK(trusted==a && !rpc_scalar(ALIAS+OFF,2) && !rpc_scalar(OTHER+OFF,2));
        }
        CHECK(!trusted && rpc_batch.completed>UINT32_MAX);
        rpc_write32(ALIAS+OFF+32,42);
        rpc_write32(OTHER+OFF+32,43);
        CHECK(rpc_scalar(ALIAS+OFF,2) && rpc_scalar(OTHER+OFF,2) && a[8]==43);
    }
    rpc_batch.completed=saved;
    puts("PASS: disjoint writes across slices, idle expiry, wrap and direct grants");
}

// Warm a single linear loop. Disjoint data writes keep the watch.
// Re-store an identical opcode twice, then patch it through an alias.
static void retry_alias(void)
{
    enum { OFF=0x6000, PAGE=(MIB+OFF)>>10, FIRST=32,
           SECOND=FIRST+2*RPC_REARM_HITS, PATCH=SECOND+2*RPC_REARM_HITS };
    const uint32_t program[]={0xe2800001,0xe0211000,0xe2822003,0xe1a0f00a};
    struct { uint32_t regs[17],pc,op; } ref[PATCH+32];
    for (unsigned run=0;run<2;run++) {
        arm_reset(CPUModel_SA110);
        updatemode(0x13);
        arm.reg[16]=0xd3;
        arm.reg[10]=OTHER+OFF;
        arm.reg[15]=arm.reg[10]+8;
        rpc_batch.reference=!run;
        for (unsigned i=0;i<4;i++) rpc_write32(ALIAS+OFF+4*i,program[i]);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        unsigned before=rpc_batch.rearmed;
#endif
        for (unsigned j=0;j<PATCH+32;j++) {
            if (j==FIRST || j==SECOND) {
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
                if (run) {
                    CHECK(watched[PAGE] && rpc_batch.rearmed==before+(j==SECOND));
                    for (int priv=0;priv<=1;priv++) {
                        mem_set_privilege(priv);
                        CHECK(!rpc_scalar(ALIAS+OFF,2) && !rpc_scalar(OTHER+OFF,2));
                    }
                }
#endif
                rpc_write32(ALIAS+OFF+256,j);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
                if (run) CHECK(watched[PAGE] && !rpc_scalar(ALIAS+OFF,2));
#endif
                rpc_write32(OTHER+OFF,program[0]);
                CHECK(!watched[PAGE]);
                // Recreate direct write grants in both banks.
                for (int priv=0;priv<=1;priv++) {
                    mem_set_privilege(priv);
                    rpc_write32(ALIAS+OFF+260,j+1);
                    rpc_write32(OTHER+OFF+264,j+2);
                    CHECK(rpc_scalar(ALIAS+OFF,2) && rpc_scalar(OTHER+OFF,2));
                }
            }
            if (j==PATCH) {
                CHECK(!watched[PAGE]);
                rpc_write8(ALIAS+OFF,7);
            }
            unsigned prev=arm.reg[0];
            CHECK(arm_exec()==200 && !arm.event);
            CHECK(arm.reg[0]==prev+50*(j<PATCH ? 1 : 7));
            if (!run) {
                memcpy(ref[j].regs,arm.reg,sizeof ref[j].regs);
                ref[j].pc=current; ref[j].op=last_op;
            } else {
                CHECK(ref[j].pc==current && ref[j].op==last_op);
                CHECK(!memcmp(ref[j].regs,arm.reg,sizeof ref[j].regs));
            }
        }
    }
}

int main(void)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    CHECK(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=1;
    arm_reset(CPUModel_SA110);
    updatemode(0x13);
    arm.reg[16]=0xd3;
    rpc_batch.trace=0; cp_count=32;
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    main_ram[RAM>>20]=RAM|0xc02;
    main_ram[CODE>>20]=main_ram[ALIAS>>20]=main_ram[OTHER>>20]=RAM_A|0xc02;
    // A three-instruction body and a one-instruction return at the very
    // last word in the same grant. No fallthrough into the next page.
    for (unsigned p=1;p<=2;p++) {
        uint32_t *ram=main_ram+p*MIB/4;
        ram[0x380/4]=0xe1a0f001; // MOV pc,r1
        ram[0x390/4]=0xe1a0f002; // MOV pc,r2
        ram[ENTRY/4]=0xe2800000|p; // ADD r0,r0,#p
        ram[ENTRY/4+1]=0xe2211001; // EOR r1,r1,#1
        ram[ENTRY/4+2]=0xea00003b; // B +0x3fc
        ram[LAST/4]=0xeaffffbf;    // B +0x300
    }
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    watch_ram=1;
    rpc_write32(CODE,42); rpc_write32(ALIAS+4,43);
    CHECK(rpc_scalar(CODE,2) && rpc_scalar(ALIAS,2));
    mem_set_privilege(0);
    CHECK(!rpc_scalar(CODE,2) && !rpc_scalar(ALIAS,2));
    rpc_write32(CODE,42); rpc_write32(ALIAS+4,43);
    CHECK(rpc_scalar(CODE,2) && rpc_scalar(ALIAS,2));
    CHECK(rpc_read32(CODE)==42);
    mem_set_privilege(1);
    CHECK(rpc_scalar(CODE,2) && rpc_scalar(ALIAS,2));
    run_page(CODE,1,32);
    run_page(ALIAS,1,32);
    // The local B pair may now form one trace. Keep the one-word
    // successor stress separate, with two indirect return veneers.
    arm.reg[1]=CODE+0x390;
    arm.reg[2]=CODE+0x380;
    arm.reg[15]=arm.reg[2]+8;
    for (unsigned j=0;j<32;++j) {
        CHECK(arm_exec()==200 && !arm.event);
        CHECK(PC==arm.reg[2] && current==arm.reg[1] && last_op==0xe1a0f002);
    }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    CHECK(rpc_batch.watches>=4 && rpc_batch.chains>=2000);
    CHECK(!rpc_scalar(CODE,2) && !rpc_scalar(ALIAS,2));
    CHECK(!rpc_multiple(0xe8820003,ALIAS+ENTRY,0));
    mem_set_privilege(0);
    CHECK(!rpc_scalar(CODE,2) && !rpc_scalar(ALIAS,2));
    mem_set_privilege(1);
#endif
    // A fresh data alias must be tracked too, even with no previous grant.
    rpc_write8(OTHER+ENTRY,3);
    CHECK(!watched[MIB>>10]);
    run_page(CODE,3,32);
    run_page(ALIAS,3,32);
    // Word and STM updates hit different aliases of physical page A.
    rpc_write32(ALIAS+ENTRY,0xe2800004);
    run_page(CODE,4,32);
    arm.reg[0]=0xe2800005;
    arm.reg[1]=0xe2211001;
    arm_store_multiple(0xe8820003,OTHER+ENTRY,0);
    run_page(ALIAS,5,32);
    run_page(CODE,5,32);
    // Same VA, different backing. Previously linked code must leave.
    mem_set_privilege(0);
    CHECK(rpc_read32(CODE+ENTRY)==0xe2800005 && rpc_scalar(CODE,1));
    mem_set_privilege(1);
    rpc_write32(RAM+(CODE>>20)*4,RAM_B|0xc02);
    mem_set_privilege(0);
    CHECK(!rpc_scalar(CODE,1) && rpc_read32(CODE+ENTRY)==0xe2800002);
    mem_set_privilege(1);
    run_page(CODE,2,32);
    run_page(ALIAS,5,32);
    rpc_write8(ALIAS+ENTRY,6);
    run_page(CODE,2,32);
    run_page(ALIAS,6,32);
    rpc_write8(CODE+ENTRY,7);
    run_page(CODE,7,32);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    CHECK(rpc_batch.unwatch>=5 && rpc_batch.modified>=5);
#endif
    trace_alias(3); trace_alias(0x13);
    retry_limits(); retry_alias();
    watch_regions(); watch_stream();
    printf("PASS: BL traces, RAM watches=%u revoked=%u rearmed=%u, linked veneers, remap, byte/word/STM aliases, chains=%u\n",
           rpc_batch.watches,rpc_batch.unwatch,rpc_batch.rearmed,rpc_batch.chains);
    free(image);free(main_ram);free(video);
    return 0;
}
