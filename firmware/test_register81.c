// SPDX-License-Identifier: GPL-2.0-only
// Differential exercise of a five-register run, its short copies and
// handoff to ordinary ALU, postindexed stores and condition checks.
#define main firmware_main
#include "icebird.c"
#undef main

enum { ROM81=0x03800000, DATA81=0x02800000, PATHS81=48, RUNS81=96 };
static unsigned digest81, retired81;

static unsigned program81(uint32_t *p,unsigned kind)
{
    if (!kind) {
        // IceBench's 16-bit pixel pair, including the loop back edge.
        static const uint32_t pixels[]={
            0xe0836001,0xe206601f,0xe1866004,0xe0238005,0xe208801f,
            0xe1866508,0xe2833001,0xe0837001,0xe207701f,0xe1877004,
            0xe0238005,0xe208801f,0xe1877508,0xe1866807,0xe4806004,
            0xe2833001,0xe3530d05,0x3affffed,0xe3a03000,0xeaffffeb,
        };
        memcpy(p,pixels,sizeof pixels);
        return sizeof pixels/sizeof *pixels;
    }
    unsigned n=0,seed=kind*0x31415927u;
    if (kind&1) p[n++]=0xe5902000; // LDR r2,[r0] for forwarding
    for (unsigned i=0;i<5+kind%19;i++) {
        seed=seed*1664525u+1013904223u;
        unsigned fn=(seed>>16)&15, test=fn>=8 && fn<=11;
        unsigned rn=fn==13 || fn==15 ? 0 : 1+seed%12;
        unsigned rd=test ? 0 : 1+(seed>>8)%12;
        unsigned cc=seed&1 ? 14 : (seed>>24)%14;
        unsigned flags=test || (seed&4);
        unsigned operand=seed&8 ? 0x02000000|(seed&4095) :
            ((seed&2) ? 0x60 : (seed&0xfe0)) | (1+(seed>>12)%12);
        p[n++]=(cc<<28)|(fn<<21)|(flags<<20)|(rn<<16)|(rd<<12)|operand;
    }
    // A PC read needs r12 scratch. A register shift supplies a third
    // input. The final store checks that dirty registers are visible.
    p[n++]=kind&2 ? 0xe09f8004 : 0xe0b68517;
    p[n++]=0xe5806004;
    p[n]=0xea000000|((-n-2)&0xffffff);
    return n+1;
}

static void trial81(unsigned mode,unsigned kind,unsigned length,unsigned i)
{
    struct result81 { ARMState cpu; unsigned pc,op,priv,psr; uint32_t ram[64]; } want={0};
    unsigned entry=i<16 ? 0 : (i/3)%length;
    unsigned irq=(i>>4)&1, pc=ROM81+4096*kind+4*entry;
    uint32_t *buf=main_ram+2*MIB/4;
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        memset(buf,0x5a,sizeof want.ram);
        for (unsigned r=0;r<15;r++) arm.reg[r]=(i*29+r)*0x31415927u;
        arm.reg[0]=DATA81;
        if (!kind) arm.reg[3]=(i*53)%320;
        arm.reg[15]=(pc+8)|(mode&16 ? i&3 : 0x0c000000|mode);
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(i&15)<<28;
        bank_a.mask=bank_a.status=irq ? 0x20 : 0;
        sync_lines();
        unsigned native=rpc_batch.translated;
        unsigned long long prior=steps;
        if (arm_exec()!=200 || steps-prior!=200 || arm.event!=irq || arm.mode!=mode)
            fatal("Register budget mode=%x path=%u i=%u fast=%u\n",mode,kind,i,fast);
        struct result81 now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode,.psr=cpsr};
        memcpy(now.ram,buf,sizeof now.ram);
        if (!fast) {
            if (native!=rpc_batch.translated) fatal("Register reference ran native code\n");
            want=now;
        } else {
            retired81+=rpc_batch.translated-native;
            if (memcmp(&now.cpu,&want.cpu,sizeof arm) || now.pc!=want.pc ||
                now.op!=want.op || now.priv!=want.priv || now.psr!=want.psr ||
                memcmp(now.ram,want.ram,sizeof want.ram))
                fatal("Register mismatch mode=%x path=%u entry=%u i=%u pc=%08x/%08x op=%08x/%08x\n",
                      mode,kind,entry,i,now.pc,want.pc,now.op,want.op);
            for (unsigned r=0;r<17;r++) digest81=digest81*31+arm.reg[r];
            for (unsigned r=0;r<64;r++) digest81=digest81*31+buf[r];
        }
    }
}

int main(void)
{
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    unsigned lengths[PATHS81];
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
    for (unsigned k=0;k<PATHS81;k++) lengths[k]=program81(image+1024*k,k);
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
        for (unsigned m=0;m<4;m++) {
            for (unsigned k=0;k<PATHS81;k++) {
                for (unsigned i=0;i<RUNS81;i++) trial81(modes[m],k,lengths[k],i);
#if defined(RPC_V81) && !defined(RPC_NO_WIDE81)
                if (!rpc_wide81) fatal("No wide pixel run\n");
#endif
            }
        }
    }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!retired81) fatal("No native register code\n");
#endif
    printf("PASS: %u register pairs digest=%08x\n",8*PATHS81*RUNS81,digest81);
    free(image); free(main_ram); free(video);
    return 0;
}
