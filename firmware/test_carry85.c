// SPDX-License-Identifier: GPL-2.0-only
// Exercise every predicate on a call, software interrupt and same-grant
// literal read. Compare short native prefixes with single stepping.
#define main firmware_main
#include "icebird.c"
#undef main

enum { START85=0x02100400, ALIAS85=0x02200400, DATA85=0x02300000,
       SWI85=14, LITERAL85=28, PATHS85=42, RUNS85=96 };
static unsigned pairs85,digest85;

static unsigned branch85(unsigned cc,unsigned from,unsigned to)
{
    return (cc<<28)|0x0a000000|((to-from-2)&0xffffff);
}

static void program85(uint32_t *p,unsigned k)
{
    for (int i=-200;i<-1;i++) p[i]=0xe28bb001; // vary the remaining budget
    p[-1]=0xe1a0f00a;
    unsigned cond=(k%14)<<28;
    p[0]=0xe1b00000;                    // MOVS r0,r0 (keep C,V)
    p[1]=0xe0a11002;                    // ADC r1,r1,r2
    if (k<SWI85) {
        p[2]=branch85(k%14,2,96)|0x01000000;
        p[96]=0xe0b33001;
        p[97]=0xe033300e;               // include complete guest LR
        p[98]=0xe1a0f00e;
    } else if (k<LITERAL85) {
        p[2]=cond|0x0f020042;
    } else {
        p[2]=cond|((k&4) ? 0x05df2000 : 0x059f2000)|(240+(k&3));
        p[64]=0x1234fedc;
    }
    p[3]=0xe0b22063;                    // ADCS r2,r2,r3,RRX
    p[4]=0xe024400e;
    p[5]=0xe5978000;                    // force cold data guards
    p[6]=branch85(14,6,0);
}

static void trial85(unsigned mode,unsigned k,unsigned i)
{
    struct state85 { ARMState cpu; unsigned pc,op,priv,psr,calls; } want={0};
    unsigned entry=START85+4096*k, left=i<32 ? 200 : 1+i%32;
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        swi_entries=32;
        for (unsigned r=0;r<15;r++) arm.reg[r]=(i*29+r)*0x31415927u;
        if (!(i%5)) arm.reg[0]=0;
        arm.reg[7]=DATA85+(i&3);
        arm.reg[10]=entry;
        arm.reg[15]=(entry-4*(200-left)+8)|(mode&16 ? i&3 : 0x0c000000|mode);
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(i&15)<<28;
        bank_a.mask=bank_a.status=(i&16) ? 0x20 : 0;
        sync_lines();
        if (i&1) rpc_entry(DATA85,1)->tag=0;
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps-before!=200 || arm.event!=!!(i&16))
            fatal("Carry85 boundary mode=%x path=%u i=%u fast=%u\n",mode,k,i,fast);
        struct state85 now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode,.psr=cpsr,.calls=swi_entries};
        if (!fast) want=now;
        else {
            if (memcmp(&now.cpu,&want.cpu,sizeof arm) || now.pc!=want.pc ||
                now.op!=want.op || now.priv!=want.priv || now.psr!=want.psr || now.calls!=want.calls)
                fatal("Carry85 mode=%x path=%u i=%u pc=%08x/%08x lr=%08x/%08x\n",
                      mode,k,i,now.pc,want.pc,arm.reg[14],want.cpu.reg[14]);
            for (unsigned r=0;r<17;r++) digest85=digest85*31+arm.reg[r];
            digest85=digest85*31+last_op+current;
        }
    }
    ++pairs85;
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
    main_ram[0]=0xc02;
    image[2]=0xe1b0f00e;               // MOVS pc,lr
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    main_ram[START85>>20]=main_ram[ALIAS85>>20]=(RAM+MIB)|0xc02;
    main_ram[DATA85>>20]=(RAM+2*MIB)|0xc02;
    main_ram[2*MIB/4]=0xc5813497;
    for (unsigned k=0;k<PATHS85;k++) program85(main_ram+MIB/4+256+1024*k,k);
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    for (unsigned stream=0;stream<2;stream++) {
        rpc_stream_mode(stream);
        watch_ram=!stream;
        for (unsigned k=0;k<PATHS85;k++) {
#if defined(RPC_CARRY85) && defined(RPC_REQUIRE_NATIVE)
            unsigned edges=rpc_batch.carry85,flags=rpc_batch.flags85;
#endif
            for (unsigned m=0;m<4;m++) {
                if (k>=SWI85 && k<LITERAL85 && (m&1)) continue; // enter from USR
                for (unsigned i=0;i<RUNS85;i++) {
                    if (i==RUNS85/2) {
                        // Alter the callee, SWI predicate or literal through an alias.
                        unsigned index=k<SWI85 ? 96 : k<LITERAL85 ? 2 : 64;
                        unsigned op=k<SWI85 ? 0xe2933001+4*stream+m :
                            k<LITERAL85 ? (((k%14)^1)<<28)|0x0f020042 :
                            0xabdec012+4*stream+m;
                        rpc_write32(ALIAS85+4096*k+4*index,op);
                    }
                    trial85(modes[m],k,i);
                }
            }
#if defined(RPC_CARRY85) && defined(RPC_REQUIRE_NATIVE)
            if (!stream && (rpc_batch.carry85==edges || rpc_batch.flags85==flags))
                fatal("Carry85 missing live NZCV path %u\n",k);
#endif
        }
    }
    printf("PASS: %u carry pairs digest=%08x\n",pairs85,digest85);
    free(image); free(main_ram); free(video);
    return 0;
}
