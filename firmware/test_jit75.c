// SPDX-License-Identifier: GPL-2.0-only
// Compile this exact program against v74 as well. A taken conditional
// exits straight to the next link. A false predicate may proceed to a
// short body. Force both return paths, an entry guard on the
// next grant, cold successors and the final one-word budget.
#define main firmware_main
#include "icebird.c"
#undef main

enum { FROM75=0x03800000, DATA75=0x02800000, PREFIX75=12 };
static unsigned pairs75,links75,guards75,short75,tail75;

static void trial75(unsigned mode,unsigned kind,unsigned offset,unsigned iter)
{
    struct sample75 { ARMState cpu; unsigned pc,op,priv; } wanted={0};
    unsigned base=FROM75+4096*kind;
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned r=0;r<15;r++) arm.reg[r]=(iter+9*r)*0x31415927u;
        arm.reg[7]=DATA75;
        arm.reg[10]=base+1024;
        arm.reg[11]=base;
        arm.reg[15]=(base+8+4*offset) | (mode&16 ? iter&3u : (0x0c000000|mode));
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(iter&15)<<28;
        main_ram[2*MIB/4]=iter;
        main_ram[2*MIB/4+1]=arm.reg[10] | ((iter>>2)&3);
        if (iter&1) {
            (void)rpc_read32(DATA75);
        } else {
            rpc_entry(DATA75,1)->tag=0;
#ifdef RPC_READ_WAY
            rpc_entry(DATA75,RPC_READ_WAY)->tag=0;
#endif
        }
        unsigned links=rpc_batch.chains,guards=rpc_batch.guards;
        unsigned short_count=rpc_batch.partial,tails=rpc_batch.tails;
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps-before!=200 || arm.mode!=mode || arm.event)
            fatal("JIT75 boundary mode=%x kind=%u offset=%u i=%u\n",mode,kind,offset,iter);
        if (!fast && links!=rpc_batch.chains) fatal("JIT75 reference entered native code\n");
        if (fast) {
            links75+=rpc_batch.chains-links;
            guards75+=rpc_batch.guards-guards;
            short75+=rpc_batch.partial-short_count;
            tail75+=rpc_batch.tails-tails;
        }
        struct sample75 got={.cpu=arm,.pc=current,.op=last_op,.priv=memmode};
        if (!fast) wanted=got;
        else if (memcmp(&got.cpu,&wanted.cpu,sizeof arm) || got.pc!=wanted.pc ||
                 got.op!=wanted.op || got.priv!=wanted.priv)
            fatal("JIT75 mismatch mode=%x kind=%u offset=%u i=%u pc=%08x/%08x op=%08x/%08x\n",
                  mode,kind,offset,iter,got.pc,wanted.pc,got.op,wanted.op);
    }
    ++pairs75;
}

int main(void)
{
    static const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    static const uint32_t branch[]={
        0x01a0f00a, // MOVEQ pc,r10
        0x0597f004, // LDREQ pc,[r7,#4]
        0x08978001, // LDMEQIA r7,{r0,pc}
        0x0a000000 | (256-PREFIX75-2) // BEQ next grant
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
    main_ram[FROM75>>20]=0xc02;
    main_ram[DATA75>>20]=(RAM+2*MIB)|0xc02;
    for (unsigned k=0;k<4;k++) {
        uint32_t *p=image+1024*k;
        for (unsigned i=0;i<PREFIX75;i++) p[i]=0xe2833001; // ADD r3,r3,#1
        p[PREFIX75]=branch[k];
        p[PREFIX75+1]=0xe0244003; // EOR r4,r4,r3
        p[PREFIX75+2]=0xe1a0f00a; // MOV pc,r10
        p[256]=0xe5972000; // LDR r2,[r7], guard at prefix zero
        p[257]=0xe0255002; // EOR r5,r5,r2
        p[258]=0xe1a0f00b; // MOV pc,r11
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
            for (unsigned kind=0;kind<4;kind++)
                for (unsigned offset=0;offset<=PREFIX75;offset++)
                    for (unsigned i=0;i<32;i++) trial75(modes[k],kind,offset,i);
    }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!links75 || !guards75 || !short75 || !tail75)
        fatal("JIT75 no coverage links=%u guards=%u short=%u tails=%u\n",links75,guards75,short75,tail75);
#endif
    printf("PASS: %u paired JIT75 windows, links=%u guards=%u short=%u tails=%u\n",
           pairs75,links75,guards75,short75,tail75);
    free(image); free(main_ram); free(video);
    return 0;
}
