// SPDX-License-Identifier: GPL-2.0-only
// Stress the A32 entry and exit ABI. The first LDR can miss before
// any retirement, after a local lap or after a linked predecessor.
// In each case compare every register and the final published opcode.
#define main firmware_main
#include "icebird.c"
#undef main

enum { CODE73=0x03800000, DATA73=0x02800000 };
static unsigned pairs73, initial73, late73;

static void pair73(unsigned mode,unsigned path,unsigned iteration)
{
    struct sample73 { ARMState cpu; unsigned pc,op,priv; } want={0};
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned r=0;r<15;r++) arm.reg[r]=(iteration+3*r)*0x31415927u;
        arm.reg[7]=DATA73;
        arm.reg[11]=CODE73;
        unsigned start=path==2 ? CODE73+1024 : CODE73;
        arm.reg[15]=(start+8) | (mode&16 ? iteration&3u : (0x0c000000|mode));
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(iteration&15)<<28;
        main_ram[2*MIB/4]=iteration+37;
        main_ram[2*MIB/4+256]=~(iteration*101u);
        if (path==1) (void)rpc_read32(DATA73);
        unsigned miss=DATA73+(path==1 ? 1024 : 0);
        rpc_entry(miss,1)->tag=0;
#ifdef RPC_READ_WAY
        rpc_entry(miss,RPC_READ_WAY)->tag=0;
#endif
        unsigned empty=rpc_batch.empty_guards,guards=rpc_batch.guards;
        unsigned long long prior=steps;
        if (arm_exec()!=200 || steps-prior!=200 || arm.mode!=mode || arm.event)
            fatal("Entry73 boundary mode=%x path=%u\n",mode,path);
        if (!fast && guards!=rpc_batch.guards) fatal("Entry73 native reference\n");
        if (fast && path==0) initial73+=rpc_batch.empty_guards-empty;
        if (fast && path) late73+=rpc_batch.guards-guards;
        struct sample73 now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode};
        if (!fast) want=now;
        else if (memcmp(&now.cpu,&want.cpu,sizeof arm) || now.pc!=want.pc ||
                 now.op!=want.op || now.priv!=want.priv)
            fatal("Entry73 mismatch mode=%x path=%u i=%u pc=%08x/%08x op=%08x/%08x\n",
                  mode,path,iteration,now.pc,want.pc,now.op,want.op);
    }
    ++pairs73;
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
    main_ram[CODE73>>20]=0xc02;
    main_ram[DATA73>>20]=(RAM+2*MIB)|0xc02;
    image[0]=0xe5970000; // LDR r0,[r7]
    image[1]=0xe0911000; // ADDS r1,r1,r0
    image[2]=0xe2277b01; // EOR r7,r7,#1024
    image[3]=0xeafffffb; // B start
    image[256]=0xe2822001; // ADD r2,r2,#1
    image[257]=0xe1a0f00b; // MOV pc,r11
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    for (unsigned stream=0;stream<2;stream++) {
        rpc_stream_mode(stream);
        for (unsigned k=0;k<4;k++)
            for (unsigned path=0;path<3;path++)
                for (unsigned i=0;i<128;i++) pair73(modes[k],path,i);
    }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!initial73 || !late73) fatal("Entry73 missing guards initial=%u late=%u\n",initial73,late73);
#endif
    printf("PASS: %u paired entry windows, initial=%u late=%u, desktop and stream\n",
           pairs73,initial73,late73);
    free(image); free(main_ram); free(video);
    return 0;
}
