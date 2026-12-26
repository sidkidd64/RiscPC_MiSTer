// SPDX-License-Identifier: GPL-2.0-only
// Alternate two SWI handlers through a writable literal in a different
// 1 KiB grant. Vary the return width, flags, and the final budget.
// Compare all active and inactive register banks after every arm_exec.
#define main firmware_main
#include "icebird.c"
#undef main
enum { START=0x02100080, LITERAL=0x400, ALT=0x02200400, H=0x03801000, N=513 };
static struct run83 {
    ARMState cpu;
    unsigned pc,op,mode,priv,calls;
    uint32_t *aliases[16];
} oracle83[N];
static unsigned sum83;

static void trial83(unsigned mode,unsigned ref,unsigned stream)
{
    rpc_batch.reference=ref;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    arm.reg[15]=(START+8) | (mode&16 ? 0 : 0x2c000000);
    arm.reg[16]=0x200000c0|mode;
    swi_entries=32;
    rpc_batch.trace=0;
    rpc_stream_mode(stream);
#ifdef RPC_V83
    unsigned vectors=rpc_batch.vector83, resumes=rpc_batch.resume83;
#endif
    for (unsigned j=0;j<N;j++) {
        // The instruction at 8 uses PC+8+1008. Do not cache its literal.
        if (j%7==0) rpc_write32(ALT,H+((j/7)&1)*0x400);
        if (arm_exec()!=200 || arm.event) fatal("Vector83 boundary\n");
        struct run83 now={.cpu=arm,.pc=current,.op=last_op,.mode=cpsr,
                          .priv=memmode,.calls=swi_entries};
        memcpy(now.aliases,usrregs,sizeof now.aliases);
        if (ref) oracle83[j]=now;
        else {
            if (memcmp(oracle83+j,&now,sizeof now))
                fatal("Vector83 mismatch mode=%x sample=%u pc=%08x/%08x\n",
                       mode,j,oracle83[j].pc,current);
            sum83=(sum83*33u)^current^arm.reg[0]^arm.reg[3]^swi_entries;
        }
    }
    if (!arm.reg[3] || !arm.reg[4]) fatal("Both SWI handlers required\n");
#if defined(RPC_V83) && !defined(RPC_NO_VECTOR83)
    unsigned a=rpc_batch.vector83-vectors,b=rpc_batch.resume83-resumes;
    if (ref || stream) {
        if (a || b) fatal("Bridge enabled in control or stream\n");
    } else {
        printf("Bridge83 mode=%u vector=%u resume=%u\n",mode,a,b);
        if (a<1000 || b<1000) fatal("No live vector or banked return\n");
    }
#elif defined(RPC_V83)
    (void)vectors; (void)resumes;
#endif
}
int main(void)
{
    const uint32_t caller[]={0xe2800001,0xe3100001,0xef020042,0xe2811001,0xeafffffa};
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation\n");
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=1; arm_reset(CPUModel_SA110); cp_count=32;
    main_ram[0]=main_ram[ALT>>20]=(RAM+2*MIB)|0xc02;
    main_ram[H>>20]=0xc02;
    main_ram[START>>20]=(RAM+MIB)|0xc02;
    main_ram[(2*MIB+8)/4]=0xe59ff3f0;
    for (unsigned i=0;i<2;i++) {
        uint32_t *code=image+(0x1000+i*0x400)/4;
        code[0]=i ? 0xe2844001 : 0xe2833001;
        code[1]=0xe14f5000;
        code[2]=0xe1b0f00e;
    }
    memcpy(main_ram+(MIB+START%MIB)/4,caller,sizeof caller);
    watch_ram=1; rpc_rom_base=image; rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM); cp15_write(0xee030f10,1); cp15_write(0xee010f10,0x127d);
    rpc_input_reset(); rpc_realtime=rpc_pcm_live=1;
    for (unsigned stream=0;stream<2;stream++)
        for (unsigned mode=0;mode<=16;mode+=16) {
            trial83(mode,1,stream);
            trial83(mode,0,stream);
        }
    printf("PASS: %u vector pairs, live cross-page literal, USR26/32, stream, digest=%08x\n",4*N,sum83);
    free(image);free(main_ram);free(video);
    return 0;
}
