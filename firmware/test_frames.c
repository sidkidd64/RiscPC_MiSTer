// SPDX-License-Identifier: GPL-2.0-only
// Cross-check the ARMv4 user-register transfer forms on the very same
// guest code, including noncontiguous inactive banks and pipelined PC.
#define main firmware_main
#include "icebird.c"
#undef main
enum { FRAME_PC=0x1000, RAM_OFF=2*MIB, WINDOWS=65, COUNT=5200000 };
static struct frame_state {
    ARMState cpu;
    uint32_t *aliases[16];
    uint32_t pc,op,mode,words[12];
} reference_frames[WINDOWS];

static struct frame_state frame_snapshot(unsigned base)
{
    struct frame_state t={0};
    t.cpu=arm;
    memcpy(t.aliases,usrregs,sizeof t.aliases);
    t.pc=current; t.op=last_op; t.mode=memmode;
    memcpy(t.words,main_ram+(base-40)/4,40);
    memcpy(t.words+10,main_ram+RAM_OFF/4+16,8);
    return t;
}

static void trial_frame(unsigned mode,unsigned kind,unsigned offset)
{
    uint32_t base=RAM_OFF+offset,pc=FRAME_PC+kind*1024;
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(16|USER);
        for (unsigned r=0;r<15;r++) arm.reg[r]=0xf0012345u*(r+7);
        updatemode(mode);
        for (unsigned r=0;r<15;r++) arm.reg[r]=0x62624521u*(r+1);
        arm.reg[0]=arm.reg[4]=0;
        arm.reg[5]=RAM+RAM_OFF+256;
        arm.reg[6]=RAM+base;
        arm.reg[7]=RAM+RAM_OFF+64;
        arm.reg[15]=(pc+8)|(mode&16 ? 0 : (0x0c000000|mode));
        arm.reg[16]=0xc0|mode;
        for (unsigned r=0;r<16;r++) main_ram[RAM_OFF/4+64+r]=0xfeed0000u+r;
        memset(main_ram+(base-40)/4,0xa5,44);
        memset(main_ram+RAM_OFF/4+16,0,8);
        invalidate_mappings();
        unsigned native=rpc_batch.translated;
        for (unsigned i=0;i<WINDOWS;i++) {
            // Change the source data while the code remains hot.
            main_ram[RAM_OFF/4+64+i%7]^=0xa0123413u*i;
            unsigned long long before=steps;
            if (arm_exec()!=200 || arm.event || steps-before!=200 || arm.mode!=mode)
                fatal("Frame step mismatch mode=%x kind=%u offset=%u i=%u\n",mode,kind,offset,i);
            struct frame_state now=frame_snapshot(base);
            if (!fast) reference_frames[i]=now;
            else if (memcmp(reference_frames+i,&now,sizeof now))
                fatal("Frame bank mismatch mode=%x kind=%u offset=%u i=%u pc=%08x op=%08x\n",
                      mode,kind,offset,i,current,last_op);
        }
        if (arm.reg[0]!=1000 || arm.reg[4]!=1000 || arm.reg[6]!=RAM+base || PC!=pc ||
            (!fast && rpc_batch.translated!=native)) fatal("Frame state mismatch\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_USER_MULTI)
        if (fast && offset==1024 && kind==0 && rpc_batch.translated-native<WINDOWS*155)
            fatal("Missing native frame transfers mode=%x\n",mode);
#endif
    }
}
int main(int argc,char **argv)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=1; rpc_batch.trace=0;
    rpc_input_reset(); rpc_realtime=rpc_pcm_live=1;
    rpc_rom_base=image; rpc_rom_bytes=ROM_WINDOW;
    const uint32_t code[]={
        0xe2800001,0xe0911000,0xe0299000, // ADD, ADDS, EOR
        0xe966ff01, // STMDB r6!,{r0,r8-r14,pc}^
        0xe0299001, // EOR r9,r9,r1
        0xe8f67f01, // LDMIA r6!,{r0,r8-r14}^
        0xe2866004,0xe0a2200a, // ADD r6,r6,#4, ADC r2,r2,r10
        0xe8878002, // STMIA r7,{r1,pc}
        0xe8d57f00, // LDMIA r5,{r8-r14}^
        0xe2844001,0xe02bb002,0xeafffff2 // ADD, EOR, B start
    };
    unsigned runs=0;
    const unsigned modes[]={USER,FIQ,IRQ,SUPERVISOR,16|USER,16|FIQ,16|IRQ,
                            16|ABORT,16|UNDEFINED,16|SYSTEM,16|SUPERVISOR};
    for (int kind=2;kind>=0;--kind) {
        uint32_t *p=image+FRAME_PC/4+kind*256;
        memcpy(p,code,sizeof code);
        if (kind==2) { p[3]^=1u<<22; p[5]^=1u<<22; }
        if (kind==1) { p[8]=0xe8878000; p[9]=0xe9d57f00; }
        for (unsigned m=0;m<sizeof modes/sizeof *modes;m++) {
            const unsigned offsets[]={1028,1026,1024};
            for (unsigned i=0;i<3;i++) {
                trial_frame(modes[m],kind,offsets[i]);
                ++runs;
            }
        }
    }
    printf("PASS: %u paired frame windows, user banks, aliases, PC, writeback and grant edges\n",runs*WINDOWS);
    if (argc==2 && !strcmp(argv[1],"--bench")) {
        unsigned native=rpc_batch.translated;
        unsigned long long before=steps,start=rpc_now();
        for (unsigned i=0;i<COUNT/200;i++) arm_exec();
        unsigned long long elapsed=rpc_now()-start;
        struct frame_state t=frame_snapshot(RAM_OFF+1024);
        uint32_t sum=current^last_op;
        for (unsigned i=0;i<17;i++) sum=sum*31u+arm.reg[i];
        for (unsigned i=0;i<12;i++) sum=sum*31u+t.words[i];
        if (sum!=0x5f7189edu || !elapsed || steps-before!=COUNT || arm.event || PC!=FRAME_PC ||
            arm.reg[0]!=401000 || arm.reg[4]!=401000 || arm.reg[6]!=RAM+RAM_OFF+1024)
            fatal("Frame benchmark result mismatch\n");
        printf("Synthetic frames MIPS=%.2f native=%.1f%% steps=%u digest=%08x\n",
               2.0*COUNT/elapsed,100.0*(rpc_batch.translated-native)/COUNT,COUNT,sum);
    }
    free(image);free(main_ram);free(video);
    return 0;
}
