// SPDX-License-Identifier: GPL-2.0-only
// Many callers, one shared return, nested calls and revoked code. This
// synthetic workload runs unchanged against the 79/80 and 81 engines.
#define main firmware_main
#include "icebird.c"
#undef main

enum { ROM81=0x03800000, CODE81=0x03000000, ALIAS81=0x03100000, DATA81=0x02800000 };
static unsigned pairs81,links81,digest81;

static void trial81(unsigned mode,unsigned path,unsigned i)
{
    struct sample81 { ARMState cpu; unsigned pc,op,priv,word; } want={0};
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        unsigned start=path==3 ? CODE81 : ROM81+16384*path;
        for (unsigned r=0;r<15;r++) arm.reg[r]=(i*29+r)*0x31415927u;
        arm.reg[13]=DATA81;
        arm.reg[15]=(start+8) | (mode&16 ? i&3u : (0x0c000000|mode));
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(i&15)<<28;
        arm.event=(i>>6)&3;
        main_ram[2*MIB/4]=i+0xcafe;
        unsigned count=rpc_batch.chains;
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps-before!=200 || arm.mode!=mode)
            fatal("Return81 boundary mode=%x path=%u i=%u\n",mode,path,i);
        if (!fast && count!=rpc_batch.chains) fatal("Return81 native reference\n");
        if (fast) links81+=rpc_batch.chains-count;
        struct sample81 now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode,
                             .word=main_ram[2*MIB/4]};
        if (!fast) want=now;
        else if (memcmp(&now.cpu,&want.cpu,sizeof arm) || now.pc!=want.pc ||
                 now.op!=want.op || now.priv!=want.priv || now.word!=want.word)
            fatal("Return81 state mode=%x path=%u i=%u pc=%08x/%08x op=%08x/%08x\n",
                  mode,path,i,now.pc,want.pc,now.op,want.op);
    }
    for (unsigned r=0;r<17;r++) digest81=digest81*33u+arm.reg[r];
    digest81=digest81*33u+last_op+current+main_ram[2*MIB/4];
    ++pairs81;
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
    main_ram[ROM81>>20]=0xc02;
    main_ram[DATA81>>20]=(RAM+2*MIB)|0xc02;
    main_ram[CODE81>>20]=main_ram[ALIAS81>>20]=(RAM+3*MIB)|0xc02;
    for (unsigned path=0;path<4;path++) {
        uint32_t *p=path==3 ? main_ram+3*MIB/4 : image+4096*path;
        for (unsigned j=0;j<4;j++) {
            p[2*j]=0xeb000000|(1024-2*j-2); // BL word 1024
            p[2*j+1]=0xe2855001+j;          // ADD r5,r5,#1..4
        }
        p[8]=0xeafffff6; // B word 0
        p[1024]=0xe0933001; // ADDS r3,r3,r1
        p[1025]=0xe0a44003; // ADC r4,r4,r3
        if (path==1) {
            p[1026]=0xe1a0900e; // MOV r9,lr
            p[1027]=0xeb0003fb; // BL word 2048
            p[1028]=0xe1a0e009; // MOV lr,r9
            p[1029]=p[2049]=0xe1a0f00e; // MOV pc,lr
            p[2048]=0xe2922007; // ADDS r2,r2,#7
        } else if (path==2) {
            p[1026]=0xe58de000; // STR lr,[sp]
            p[1027]=0xe89d8000; // LDMIA sp,{pc}
        } else p[1026]=0xe1a0f00e;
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
#ifdef RPC_HOT80
    rpc_profile80=getenv("RISCPC_PROFILE80")!=NULL;
    rpc_profile79=getenv("RISCPC_PROFILE79")!=NULL;
#endif
    for (unsigned stream=0;stream<2;stream++) {
        rpc_stream_mode(stream);
        for (unsigned k=0;k<4;k++)
            for (unsigned path=0;path<4;path++) {
                for (unsigned i=0;i<1024;i++) {
                    if (path==3 && i==752)
                        rpc_write32(ALIAS81+4,0xe2855011+(k+4*stream));
                    if (path==3 && i==864)
                        rpc_write32(ALIAS81+4096,0xe2933011+(k+4*stream));
                    trial81(modes[k],path,i);
                }
            }
    }
#if defined(RPC_V81) && !defined(RPC_NO_RAS81)
    printf("Return81 calls=%u returns=%u paired=%u probes=%u hit=%u seeded=%u\n",
           rpc_return81[0],rpc_return81[1],rpc_return81[2],rpc_return81[3],
           rpc_return81[4],rpc_return81[5]);
    if (!rpc_return81[4] || !rpc_return81[5] || rpc_return81[4]>rpc_return81[3] ||
        rpc_return81[2]>rpc_return81[0] || rpc_return81[2]>rpc_return81[1] ||
        rpc_return81[5]>rpc_return81[2])
        fatal("Return81 coverage\n");
#endif
    printf("PASS: %u paired return windows, %u links digest=%08x\n",pairs81,links81,digest81);
    free(image); free(main_ram); free(video);
    return 0;
}
