// SPDX-License-Identifier: GPL-2.0-only
// Differential exercise of trained taken branches and dynamic returns.
// Compile the same workload with each pinned CPU. No ROM file required.
#define main firmware_main
#include "icebird.c"
#undef main

enum { ROM80=0x03800000, CODE80=0x03000000, ALIAS80=0x03100000, DATA80=0x02800000 };
static unsigned pairs80,links80,digest80;

static void trial80(unsigned mode,unsigned path,unsigned i)
{
    struct sample80 { ARMState cpu; unsigned pc,op,priv; } want={0};
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        unsigned start=path==5 ? CODE80 : ROM80+4096*path;
        // A stable training period, then within-page and cross-page
        // changes, low PC bits, flag dependencies and masked interrupts.
        unsigned cold=i>=768 && (i%3);
        unsigned target=start+(!cold ? 128 : (i&1) ? 256 : 1152);
        for (unsigned r=0;r<15;r++) arm.reg[r]=(i*29+r)*0x31415927u;
        arm.reg[0]=!cold;
        arm.reg[7]=DATA80;
        arm.reg[10]=target|((i>>2)&3);
        arm.reg[11]=start;
        arm.reg[15]=(start+8) | (mode&16 ? i&3u : (0x0c000000|mode));
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(i&15)<<28;
        arm.event=(i>>6)&3;
        main_ram[2*MIB/4]=i+0xcafe;
        main_ram[2*MIB/4+1]=arm.reg[10];
        unsigned count=rpc_batch.chains;
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps-before!=200 || arm.mode!=mode)
            fatal("Trace80 boundary mode=%x path=%u i=%u\n",mode,path,i);
        if (!fast && count!=rpc_batch.chains) fatal("Trace80 native reference\n");
        if (fast) links80+=rpc_batch.chains-count;
        struct sample80 now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode};
        if (!fast) want=now;
        else if (memcmp(&now.cpu,&want.cpu,sizeof arm) || now.pc!=want.pc ||
                 now.op!=want.op || now.priv!=want.priv)
            fatal("Trace80 state mode=%x path=%u i=%u pc=%08x/%08x op=%08x/%08x\n",
                  mode,path,i,now.pc,want.pc,now.op,want.op);
    }
    for (unsigned r=0;r<17;r++) digest80=digest80*33u+arm.reg[r];
    digest80=digest80*33u+last_op+current;
    ++pairs80;
}

int main(void)
{
    static const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    static const uint32_t tail[]={
        0x1a00001b, // BNE word 32
        0xe1a0f00a, // MOV pc,r10
        0xe597f004, // LDR pc,[r7,#4]
        0xe8978001, // LDMIA r7,{r0,pc}
        0xe1a0e00f, // MOV lr,pc with a following MOV pc,r10
        0x1a00001b  // as above on watched RAM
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
    cp_count=32;
    main_ram[ROM80>>20]=0xc02;
    main_ram[DATA80>>20]=(RAM+2*MIB)|0xc02;
    main_ram[CODE80>>20]=main_ram[ALIAS80>>20]=(RAM+3*MIB)|0xc02;
    for (unsigned path=0;path<sizeof tail/sizeof *tail;path++) {
        uint32_t *p=path==5 ? main_ram+3*MIB/4 : image+1024*path;
        p[0]=0xe0933001; // ADDS r3,r3,r1
        p[1]=0xe0a44003; // ADC r4,r4,r3
        p[2]=0xe3500000; // CMP r0,#0
        p[3]=tail[path];
        p[4]=path==4 ? 0xe1a0f00a : 0xe2855001;
        p[5]=0xe1a0f00b;
        p[32]=0xe0b66004;
        p[33]=0xe1a0f00b;
        p[64]=0xe2944007;
        p[65]=0xe1a0f00b;
        p[288]=0xe2922007;
        p[289]=0xe1a0f00b;
    }
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    watch_ram=1;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
#ifdef RPC_PATH80
    rpc_profile80=getenv("RISCPC_PROFILE80")!=NULL;
    rpc_profile79=getenv("RISCPC_PROFILE79")!=NULL;
#endif
    for (unsigned stream=0;stream<2;stream++) {
        rpc_stream_mode(stream);
        for (unsigned k=0;k<4;k++)
            for (unsigned path=0;path<sizeof tail/sizeof *tail;path++) {
                for (unsigned i=0;i<1024;i++) {
                    if (path==5 && i==752)
                        rpc_write32(ALIAS80+128,0xe2866001+(k+4*stream));
                    trial80(modes[k],path,i);
                }
            }
    }
#ifdef RPC_HOT80
    printf("Trace80 samples=%u edges=%u rebuild=%u direct=%u indirect=%u hit=%u miss=%u\n",
           rpc_trace80.samples,rpc_trace80.edges,rpc_trace80.rebuild,rpc_trace80.direct,
           rpc_trace80.indirect,rpc_trace80.hit,rpc_trace80.miss);
    if (!rpc_trace80.direct || !rpc_trace80.indirect || !rpc_trace80.rebuild ||
        (rpc_profile80 && (!rpc_trace80.hit || !rpc_trace80.miss)) ||
        (!rpc_profile80 && (rpc_trace80.hit || rpc_trace80.miss)))
        fatal("Trace80 coverage\n");
#endif
    printf("PASS: %u paired trace windows, %u links digest=%08x\n",pairs80,links80,digest80);
    free(image); free(main_ram); free(video);
    return 0;
}
