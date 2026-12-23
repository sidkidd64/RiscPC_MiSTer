// SPDX-License-Identifier: GPL-2.0-only
// Alternate same-grant and cross-grant indirect links. Both pairs
// load a literal below their own grant, so an incorrectly merged high
// fetch tag cannot accidentally match the requested data address.
#define main firmware_main
#include "icebird.c"
#undef main
enum { TEXT=0x02100000, MIRROR=0x02200000, WINDOWS=272 };
struct edge_state {
    ARMState cpu;
    unsigned pc,op,priv;
};
static struct edge_state oracle[WINDOWS];

static void edge_trial(unsigned mode, unsigned offset)
{
    const unsigned a=TEXT+offset+0x800, b=a+0x3f0, c=a+0x400, d=c+0x3ec;
    const unsigned path[]={a,a+4,a+8,a+12,b,b+4,b+8,b+12,
                           c,c+4,c+8,c+12,d,d+4,d+8,d+12,d+16};
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        arm.reg[10]=a; arm.reg[11]=b; arm.reg[12]=c; arm.reg[7]=d;
        arm.reg[15]=(a+8)|(mode&16 ? 0 : (0x0c000000|mode));
        arm.reg[16]=0xc0|mode;
        unsigned chains=rpc_batch.chains;
        for (unsigned j=0;j<WINDOWS;j++) {
            if (!(j%68)) {
                unsigned bank=1+(j/68)%2;
                main_ram[TEXT>>20]=main_ram[MIRROR>>20]=(RAM+bank*MIB)|0xc02;
                cp15_write(0xee080f17,0);
                const unsigned code[]={
                    0xe2800001,0xe51f140c,0xe0822001,0xe1a0f00b, // literal at a-1024
                    0xe2833001,0xe0233001,0xe0944002,0xe1a0f00c,
                    0xe2855001,0xe51f680c,0xe0822006,0xe1a0f007, // same literal
                    0xe2888000|bank,0xe0288006,0xe0a99003,0xe2899001,0xe1a0f00a
                };
                for (unsigned i=0;i<17;i++) rpc_write32(MIRROR+path[i]-TEXT,code[i]);
            }
            if (j%34==17) rpc_write32(MIRROR+b-TEXT,0xe2833000|j);
            rpc_write32(MIRROR+a-TEXT-1024,j*0x213af441u);
            if (!(j%19)) rpc_entry(c,0)->tag=0;
            if (!(j%13)) rpc_entry(a-1024,1)->tag=0;
            unsigned n=200*(j+1);
            if (arm_exec()!=200 || arm.mode!=mode || arm.event || PC!=path[n%17] ||
                current!=path[(n-1)%17]) fatal("Edge boundary mode=%u window=%u\n",mode,j);
            struct edge_state now={.pc=current,.op=last_op,.priv=memmode};
            memcpy(&now.cpu,&arm,sizeof arm);
            if (!fast) oracle[j]=now;
            else if (memcmp(&now,oracle+j,sizeof now))
                fatal("Edge mismatch mode=%u window=%u pc=%08x op=%08x\n",mode,j,current,last_op);
        }
        if (arm.reg[0]!=3200 || arm.reg[5]!=3200) fatal("Wrong number of edge laps\n");
        if (!fast && chains!=rpc_batch.chains) fatal("Native link in scalar reference\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        if (fast && rpc_batch.chains-chains<2000) fatal("Missing edge links\n");
#endif
    }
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
    cp_count=32;
    rpc_batch.trace=0;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    for (unsigned w=0;w<2;w++) {
        watch_ram=w;
        for (unsigned i=0;i<4;i++) edge_trial(modes[i],(4*w+i)*0x1000);
    }
    printf("PASS: %u edge pairs, same-page links, cross-page literals, remaps, aliases and revoked grants, chains=%u\n",
           8*WINDOWS,rpc_batch.chains);
    free(image); free(main_ram); free(video);
    return 0;
}
