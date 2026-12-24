// SPDX-License-Identifier: GPL-2.0-only
// Stress both ends of the packed A32 link state. Alternate two one-word
// MOV pc,Rm bodies across grants, then enter 1..24 word mutable targets
// with every short budget. Each slice must match the scalar CPU.
#define main firmware_main
#include "icebird.c"
#undef main

enum { FROM72=0x03800000, TO72=0x02100000, DATA72=0x02800000, ROUNDS72=12 };
static unsigned pairs72;

static void pair72(unsigned mode,unsigned words,unsigned left,unsigned iteration)
{
    struct sample72 { ARMState cpu; unsigned pc,op,priv; } want={0};
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned r=0;r<15;r++) arm.reg[r]=(iteration+3*r)*0x31415927u;
        arm.reg[7]=DATA72;
        arm.reg[10]=TO72+1024*words;
        arm.reg[11]=words ? arm.reg[10] : FROM72;
        unsigned start=words ? FROM72+0x800-4*(200-left) : FROM72;
        arm.reg[15]=(start+8) | (mode&16 ? iteration&3u : (0x0c000000|mode));
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(iteration&15)<<28;
        main_ram[2*MIB/4]=iteration+37*left;
        if (!(iteration%4)) rpc_entry(DATA72,1)->tag=0;
        unsigned before=rpc_batch.chains;
        unsigned long long prior=steps;
        if (arm_exec()!=200 || steps-prior!=200 || arm.mode!=mode || arm.event)
            fatal("Chain72 boundary mode=%x len=%u left=%u\n",mode,words,left);
        if (!words && PC!=FROM72) fatal("Chain72 one-word PC\n");
        if (words && arm.reg[12]!=(iteration+36)*0x31415927u+199-left)
            fatal("Chain72 prefix len=%u left=%u\n",words,left);
        if (!fast && before!=rpc_batch.chains) fatal("Chain72 native reference\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        if (!words && fast && iteration>2 && rpc_batch.chains-before!=199)
            fatal("Chain72 packed hops expected=199 got=%u\n",rpc_batch.chains-before);
#endif
        struct sample72 now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode};
        if (!fast) want=now;
        else if (memcmp(&now.cpu,&want.cpu,sizeof arm) || now.pc!=want.pc ||
                 now.op!=want.op || now.priv!=want.priv)
            fatal("Chain72 mismatch mode=%x len=%u left=%u i=%u pc=%08x/%08x op=%08x/%08x\n",
                  mode,words,left,iteration,now.pc,want.pc,now.op,want.op);
    }
    ++pairs72;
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
    main_ram[FROM72>>20]=0xc02;
    main_ram[TO72>>20]=(RAM+MIB)|0xc02;
    main_ram[DATA72>>20]=(RAM+2*MIB)|0xc02;
    image[0]=0xe1a0f00a;
    main_ram[MIB/4]=0xe1a0f00b;
    for (unsigned i=1;i<=200;i++) image[512-i]=i==1 ? 0xe1a0f00a : 0xe28cc001;
    for (unsigned n=1;n<=24;n++) {
        uint32_t *p=main_ram+MIB/4+256*n;
        for (unsigned i=0;i<n;i++) p[i]=0xe2900001;
        if (!(n&1)) p[0]=0xe5970000; // LDR r0,[r7], including cold first grants
        p[n-1]=0xe1a0f00b;
    }
    watch_ram=0; // incoming links must actually validate every snapshot
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    for (unsigned k=0;k<4;k++) {
        for (unsigned i=0;i<ROUNDS72;i++) pair72(modes[k],0,0,i);
        for (unsigned n=1;n<=24;n++)
            for (unsigned left=0;left<=25;left++)
                for (unsigned i=0;i<ROUNDS72;i++) pair72(modes[k],n,left,i);
    }
    printf("PASS: %u paired chain windows, 199 hops, 1..24 word snapshots, 0..25 tail budgets\n",pairs72);
    free(image); free(main_ram); free(video);
    return 0;
}
