// SPDX-License-Identifier: GPL-2.0-only
// Prefix overwrites R10 after translation. Alternate exact local targets,
// another virtual page at the same offset and returns to a different
// caller. Check both 26-bit modes and all four low-bit patterns in 32-bit modes.
#define main firmware_main
#include "icebird.c"
#undef main

enum { START74=0x03800000, DATA74=0x02800000 };
static unsigned pairs, hits;

static void trial74(unsigned mode,unsigned path,unsigned i)
{
    struct sample74 { ARMState cpu; unsigned pc,op,priv; } want={0};
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        unsigned start=START74+4096*path;

        unsigned arm9=i<48 ? 128 : (i%7==0 ? 1152 : i%5==0 ? 256 : 128);
        unsigned target=start+arm9;
        for (unsigned r=0;r<15;r++) arm.reg[r]=(i*29+r)*0x31415927u;
        arm.reg[7]=DATA74;
        arm.reg[9]=target|((i>>2)&3);
        arm.reg[10]=start+128;
        arm.reg[8]=start+(i>=48 && i%4==0 ? 512 : 0);
        arm.reg[11]=start;
        arm.reg[15]=(start+8) | (mode&16 ? i&3u : (0x0c000000|mode));
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(i&15)<<28;
        main_ram[2*MIB/4]=i+0xcafe;
        main_ram[2*MIB/4+1]=arm.reg[10];
        unsigned count=rpc_batch.chains;
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps-before!=200 || arm.mode!=mode || arm.event)
            fatal("ROMedge boundary mode=%x path=%u i=%u\n",mode,path,i);
        if (!fast && count!=rpc_batch.chains) fatal("ROMedge native reference\n");
        if (fast) hits+=rpc_batch.chains-count;
        struct sample74 now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode};
        if (!fast) want=now;
        else if (memcmp(&now.cpu,&want.cpu,sizeof arm) || now.pc!=want.pc ||
                 now.op!=want.op || now.priv!=want.priv)
            fatal("ROMedge state mode=%x path=%u i=%u pc=%08x/%08x op=%08x/%08x\n",
                  mode,path,i,now.pc,want.pc,now.op,want.op);
    }
    ++pairs;
}

int main(void)
{
    static const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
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
    main_ram[START74>>20]=0xc02;
    main_ram[DATA74>>20]=(RAM+2*MIB)|0xc02;
    for (unsigned path=0;path<8;path++) {
        uint32_t *p=image+1024*path;
        p[0]=0xe2933001; // ADDS r3,r3,#1
        p[1]=0xe1a0a009; // MOV r10,r9, possibly defeating prediction
        p[2]=0xe1a0f00a;
        for (unsigned k=0;k<path;k++) p[32+k]=0xe2855001;
        p[32+path]=0xe0a44003; // ADC r4,r4,r3 checks guest carry
        p[33+path]=0xe1a0b008; // MOV r11,r8, same for loop prediction
        p[34+path]=0xe1a0f00b;
        p[64]=0xe2866001;
        p[65]=0xe1a0f00b;
        p[128]=0xe2833007;
        p[129]=0xe1a0f00a;
        p[288]=0xe2855003;
        p[289]=0xe1a0f00b;
    }
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    for (unsigned stream=0;stream<2;stream++) {
        rpc_stream_mode(stream);
        for (unsigned k=0;k<4;k++)
            for (unsigned path=0;path<8;path++)
                for (unsigned i=0;i<128;i++) trial74(modes[k],path,i);
    }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!hits) fatal("ROMedge missing chain coverage %u\n",hits);
#endif
    printf("PASS: %u paired ROMedge windows, %u links, same-offset grants, speculative Rm writes and changing targets\n",
           pairs,hits);
    free(image); free(main_ram); free(video);
    return 0;
}
