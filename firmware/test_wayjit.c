// SPDX-License-Identifier: GPL-2.0-only
// Keep one page in the second read way across repeated 20-word laps.
// A miss at word zero exercises chain rollback. Later misses test prefix
// accounting, writeback and span checks. Data changes on every slice.
#define main firmware_main
#include "icebird.c"
#undef main
enum { PAGE=0x02108000, CODE=PAGE-1024, OTHER=PAGE^0x41000, SLICES=128 };
struct way_sample {
    ARMState cpu;
    unsigned pc,op,priv;
};
static struct way_sample samples[SLICES];

static void way_trial(unsigned mode)
{
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        arm.reg[7]=OTHER;
        arm.reg[15]=(CODE+8)|(mode&16 ? 0 : (0x0c000000|mode));
        arm.reg[16]=0xc0|mode;
        unsigned active=0, eligible=0;
        for (unsigned i=0;i<SLICES;i++) {
            // Most windows never straddle a grant. Some cross with
            // the LDMIA at PAGE+1020 or with the postincrement pair.
            unsigned offset=(i%8==6 ? 1012 : i%8==7 ? 1020 : i*4);
            unsigned base=PAGE+offset;
            arm.reg[8]=base;
            rpc_write32(PAGE+4,0x682683feu+i);
            for (unsigned k=0;k<4;k++)
                rpc_write32(base+k*4,0xa40fa809u*(k+1)+0x153eb311u*i);
            rpc_write32(OTHER,i*0x90000007u);
            invalidate_mappings();
            rpc_read32(PAGE);
            rpc_read32(OTHER);
            if (rpc_entry(PAGE,1)->tag!=rpc_tag(OTHER))
                fatal("Missing primary collision mode=%u\n",mode);
#ifdef RPC_READ_WAY
            struct mapping *old=rpc_entry(PAGE,RPC_READ_WAY);
            if (old->tag!=rpc_tag(PAGE)) fatal("Missing older read grant\n");
            if (i%8==5) {
                // A stale privilege tag must not authorize its backing.
                old->tag^=1;
                old->base=rpc_entry(OTHER,1)->base;
            }
#endif
            unsigned before=rpc_batch.translated;
            if (arm_exec()!=200 || arm.event || arm.mode!=mode || PC!=CODE ||
                arm.reg[8]!=base || arm.reg[14]!=(i+1)*10 || current!=CODE+76)
                fatal("Read retry boundary mode=%u slice=%u pc=%08x\n",mode,i,PC);
            if (i>=8 && i%8<5) {
                active+=rpc_batch.translated-before;
                eligible+=200;
            }
            struct way_sample now={.pc=current,.op=last_op,.priv=memmode};
            memcpy(&now.cpu,&arm,sizeof arm);
            if (!fast) samples[i]=now;
            else if (memcmp(&now,samples+i,sizeof now))
                fatal("Read retry mismatch mode=%u slice=%u\n",mode,i);
        }
        if (!fast && active) fatal("Native reference\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_READ_WAY) && !defined(RPC_NO_BRIDGE66)
        if (fast && active<eligible*9/10)
            fatal("Missing native read retries mode=%u native=%u/%u\n",mode,active,eligible);
#endif
        if (fast) printf("Read retry mode=%u native=%u/%u\n",mode,active,eligible);
    }
}

int main(void)
{
    const uint32_t program[]={
        0xe5980001,0xe0355000, // unaligned LDR then EORS
        0x15d81003,0xe0844001, // LDRBNE then ADD
        0xe4982004,0xe4983004, // two post-increment loads
        0xe8b80600,0xe2488010, // LDMIA r8!,{r9,r10} and restore base
        0xe59fb3dc,0xe026600b, // literal at PAGE+4 and EOR
        0xe597c000,0xe026600c, // primary load and EOR
        0xe5b80004,0xe2488004, // LDR r0,[r8,#4]! and restore base
        0xe0844000,0xe084400a,
        0xe0844003,0xe0844009,
        0xe28ee001,0xeaffffeb  // count laps and branch to CODE
    };
    image=calloc(1,ROM_WINDOW);
    main_ram=calloc(1,128*MIB);
    video=calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=1;
    arm_reset(CPUModel_SA110);
    cp_count=32;
    rpc_batch.trace=0;
    main_ram[CODE>>20]=(RAM+MIB)|0xc02;
    memcpy(main_ram+(MIB+CODE%MIB)/4,program,sizeof program);
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    watch_ram=1;
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    for (unsigned i=0;i<4;i++) way_trial(modes[i]);
    printf("PASS: %u paired read retry slices, stale grants, literals, unaligned, grouped and LDM spans\n",4*SLICES);
    free(image); free(main_ram); free(video);
    return 0;
}
