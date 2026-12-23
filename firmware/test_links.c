// SPDX-License-Identifier: GPL-2.0-only
// A ROM caller repeatedly enters a mutable RAM successor with its
// last opcode at the end of the grant. Change every word in turn via
// a second VA. A stale hit is visible in the very next 200-step slice.
#define main firmware_main
#include "icebird.c"
#undef main

enum { ENTRY=0x03800000, TEXT=0x02100000, MIRROR=0x02200000,
       MAX_WORDS=24, WARM=16, SPACING=6 };
struct link_result {
    ARMState cpu;
    unsigned pc,op,priv;
};
static struct link_result truth[WARM+SPACING*MAX_WORDS];
static unsigned check_link(unsigned mode,unsigned words)
{
    unsigned offset=words*1024-words*4;
    unsigned runs=WARM+SPACING*words;
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        arm.reg[10]=TEXT+offset;
        arm.reg[11]=ENTRY;
        arm.reg[12]=ENTRY+64;
        arm.reg[15]=(ENTRY+8)|(mode&16 ? 0 : (0x0c000000|mode));
        arm.reg[16]=0xc0|mode;
        for (unsigned i=0;i<words;i++)
            rpc_write32(MIRROR+offset+4*i,i+1==words ? 0xe1a0f00b : 0xe2811001);
        unsigned chains=rpc_batch.chains;
        for (unsigned j=0;j<runs;j++) {
            // Enter from the same caller each time, so that a checked
            // link rather than the C entry point sees each changed word.
            // Snapshot addressing uses the pipelined PC. In a 32-bit
            // mode an MRC may leave either low bit set. Exercise all
            // four patterns at every length, including offsets where
            // the pipeline has already crossed the end of the grant.
            unsigned low=(mode&16 ? j : mode)&3u;
            arm.reg[15]=(ENTRY+8)|(arm.reg[15]&~(arm.r15_mask|3u))|low;
            if (j>=WARM && (j-WARM)%SPACING==0) {
                unsigned i=(j-WARM)/SPACING;
                rpc_write32(MIRROR+offset+4*i,i+1==words ? 0xe1a0f00c : 0xe2811002);
            }
            unsigned long long prior=steps;
            if (arm_exec()!=200 || steps!=prior+200 || arm.mode!=mode || arm.event ||
                (arm.reg[15]&3u)!=low)
                fatal("Snapshot boundary mode=%u words=%u slice=%u\n",mode,words,j);
            struct link_result now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode};
            if (!fast) truth[j]=now;
            else if (memcmp(&now,truth+j,sizeof now))
                fatal("Snapshot mismatch mode=%u words=%u slice=%u pc=%08x/%08x op=%08x/%08x\n",
                      mode,words,j,current,truth[j].pc,last_op,truth[j].op);
        }
        if (!arm.reg[3] || !arm.reg[4]) fatal("Both returns must execute\n");
        if (!fast && rpc_batch.chains!=chains) fatal("Native link in scalar reference\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        if (fast && rpc_batch.chains-chains<runs*2)
            fatal("Insufficient mutable links mode=%u words=%u chains=%u\n",
                  mode,words,rpc_batch.chains-chains);
#endif
    }
    return runs;
}

int main(void)
{
    image=calloc(1,ROM_WINDOW);
    main_ram=calloc(1,128*MIB);
    video=calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=1;
    arm_reset(CPUModel_SA110);
    rpc_batch.trace=0;
    cp_count=32;
    main_ram[ENTRY>>20]=0xc02;
    main_ram[TEXT>>20]=main_ram[MIRROR>>20]=(RAM+MIB)|0xc02;
    image[0]=0xe2833001;     // ADD r3,r3,#1
    image[16]=0xe2844001;    // ADD r4,r4,#1
    image[1]=image[17]=0xe1a0f00a; // MOV pc,r10
    watch_ram=0;             // force snapshots even during steady state
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    unsigned pairs=0;
    for (unsigned m=0;m<4;m++)
        for (unsigned n=1;n<=MAX_WORDS;n++) pairs+=check_link(modes[m],n);
    printf("PASS: %u paired mutable successor windows, 1..24 words, every alias edit, grant ends, chains=%u\n",
           pairs,rpc_batch.chains);
    free(image); free(main_ram); free(video);
    return 0;
}
