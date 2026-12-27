// SPDX-License-Identifier: GPL-2.0-only
// A long 24-op target and many starting positions. In particular with
// 20..23 steps left after the jump there is room after the 16-word copy.
// Require real execution beyond a short return, not just a cache lookup.
#define main firmware_main
#include "icebird.c"
#undef main
enum { TARGET84=0x02100400, OTHER84=0x02200400, MEM84=0x02800000 };
static unsigned pairs84,hash84;

static void trial84(unsigned mode,unsigned path,unsigned round,unsigned left)
{
    struct expected84 { ARMState cpu; unsigned site,op,priv,data; } want={0};
    uint32_t entry=TARGET84+4096*path;
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned i=0;i<15;i++) arm.reg[i]=(i+round)*0x31415927u+left;
        arm.reg[8]=MEM84;
        arm.reg[10]=entry;
        arm.reg[11]=0;
        arm.reg[15]=(entry-4*(200-left)+8)|(mode&16 ? round&3 : 0x0c000000|mode);
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(round&15)<<28;
        bank_a.mask=bank_a.status=(round&16) ? 0x20 : 0;
        sync_lines();
        uint32_t *ram=main_ram+2*MIB/4;
        ram[0]=round; ram[1]=left;
        if (path && (round&1)) {
            rpc_entry(MEM84,1)->tag=0;
#ifdef RPC_READ_WAY
            rpc_entry(MEM84,RPC_READ_WAY)->tag=0;
#endif
        }
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps-before!=200 || arm.mode!=mode || arm.event!=!!(round&16) ||
            PC!=entry+4*(left%24) || current!=entry+4*(left-1) || arm.reg[11]!=199-left)
            fatal("Tail84 boundary mode=%x path=%u left=%u round=%u fast=%u\n",mode,path,left,round,fast);
        struct expected84 got={.cpu=arm,.site=current,.op=last_op,.priv=memmode,.data=ram[1]};
        if (!fast) want=got;
        else {
            if (memcmp(&got.cpu,&want.cpu,sizeof arm) || got.site!=want.site ||
                got.op!=want.op || got.priv!=want.priv || got.data!=want.data)
                fatal("Tail84 mismatch mode=%x path=%u round=%u left=%u\n",mode,path,round,left);
            for (unsigned r=0;r<17;r++) hash84=hash84*33+arm.reg[r];
            hash84=hash84*33+current+last_op+ram[1];
        }
    }
    ++pairs84;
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
    main_ram[TARGET84>>20]=main_ram[OTHER84>>20]=(RAM+MIB)|0xc02;
    main_ram[MEM84>>20]=(RAM+2*MIB)|0xc02;
    for (unsigned path=0;path<2;path++) {
        uint32_t *p=main_ram+MIB/4+256+1024*path;
        for (int j=-200;j<-1;j++) p[j]=0xe28bb001;
        p[-1]=0xe1a0f00a;
        for (unsigned j=0;j<23;j++)
            p[j]=(j&1) ? 0xe0b11000 : 0xe2900001; // ADCS and ADDS
        if (path) {
            p[16]=0xe5982000; // LDR r2,[r8] may hit a cold grant at prefix zero
            p[17]=0xe0b11002;
            p[19]=0xe5881004; // STR r1,[r8,#4]
        }
        p[23]=0xe1a0f00a;
    }
    watch_ram=1;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    for (unsigned stream=0;stream<2;stream++) {
        rpc_stream_mode(stream);
#ifdef RPC_V84
        rpc_profile79=rpc_profile80=1;
        rpc_count79_begin(2*stream);
        unsigned prior=rpc_batch.tail84.continued;
#endif
        for (unsigned k=0;k<4;k++)
            for (unsigned path=0;path<2;path++)
                for (unsigned round=0;round<64;round++) {
                    if (round==32)
                        rpc_write32(OTHER84+4096*path+4*18,0xe2900002+k+4*stream);
                    for (unsigned left=4;left<=24;left++)
                        trial84(modes[k],path,round,left);
                }
#ifdef RPC_V84
        rpc_count79_end(2*stream,1);
        unsigned continued=rpc_batch.tail84.continued-prior;
#if defined(RPC_REQUIRE_NATIVE) && defined(RPC_TAIL84)
        if (!continued || rpc_batch.tail84.fit<rpc_batch.tail84.continued ||
            rpc_batch.tail84.words<rpc_batch.tail84.continued)
            fatal("Tail84 continuation missing stream=%u\n",stream);
#else
        (void)continued;
#endif
#endif
    }
    printf("PASS: %u tail pairs, flags, alias, held IRQ and guard digest=%08x\n",pairs84,hash84);
    free(image); free(main_ram); free(video);
    return 0;
}
