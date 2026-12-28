// SPDX-License-Identifier: GPL-2.0-only
// Exercise both restart directions with mutable SWI sites, two handler
// keys, resets, revoked fetch grants and a masked IRQ. Compare the entire
// SA-110 state and last instruction against the upstream interpreter.
#define main firmware_main
#include "icebird.c"
#undef main

enum { START89=0x02100080, ALIAS89=0x02200080, VECTOR89=0x02300400,
       ROM89=0x03801000, SLICES89=389 };
static struct result89 {
    ARMState cpu;
    uint32_t *aliases[16];
    unsigned site,op,psr,priv,calls;
} oracle89[SLICES89];
static unsigned digest89;

static void trial89(unsigned mode,unsigned ref,unsigned stream)
{
    rpc_batch.reference=ref;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    arm.reg[15]=(START89+8)|(mode&16 ? 0 : 0x2c000000);
    arm.reg[16]=0x200000c0|mode;
    rpc_stream_mode(stream);
    swi_entries=32;
    rpc_batch.trace=0;
#ifdef RPC_DISPATCH89
    unsigned entries=rpc_entries89,hits=rpc_hits89;
#endif
    for (unsigned j=0;j<SLICES89;j++) {
        const uint32_t words[]={0xef020042,0xe2822001,0x0f020042,0xef020042};
        if (!(j%23)) rpc_write32(ALIAS89+8,words[(j/23)&3]);
        if (!(j%11)) rpc_write32(VECTOR89,ROM89+((j/11)&1)*1024);
        if (!(j%89)) rpc_reset_translations();
        if (!(j%19)) rpc_entry(ROM89,0)->tag=0;
        bank_a.mask=bank_a.status=(j%43==37) ? 0x20 : 0;
        sync_lines();
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps-before!=200 || arm.event!=(j%43==37))
            fatal("Desktop89 boundary mode=%u ref=%u j=%u\n",mode,ref,j);
        struct result89 now={.cpu=arm,.site=current,.op=last_op,
                             .psr=cpsr,.priv=memmode,.calls=swi_entries};
        memcpy(now.aliases,usrregs,sizeof now.aliases);
        if (ref) oracle89[j]=now;
        else {
            if (memcmp(&now,oracle89+j,sizeof now))
                fatal("Desktop89 mismatch mode=%u stream=%u j=%u pc=%08x/%08x op=%08x/%08x\n",
                      mode,stream,j,current,oracle89[j].site,last_op,oracle89[j].op);
            digest89=(digest89*33u)^current^last_op^arm.reg[0]^arm.reg[4]^swi_entries;
        }
    }
    if (!arm.reg[2] || !arm.reg[3] || !arm.reg[4])
        fatal("Desktop89 alias or handler not exercised\n");
    bank_a.mask=bank_a.status=0;
    sync_lines();
#ifdef RPC_DISPATCH89
    entries=rpc_entries89-entries;
    hits=rpc_hits89-hits;
    if (ref || stream) {
        if (entries || hits) fatal("Desktop89 bridge used outside native desktop\n");
    } else {
        if (hits<1000 || hits>=entries)
            fatal("Desktop89 missing restart matches or misses %u/%u\n",hits,entries);
        printf("Desktop89 mode=%u entries=%u hits=%u\n",mode,entries,hits);
    }
#endif
}

int main(void)
{
    const uint32_t caller[]={0xe2800001,0xe3100001,0xef020042,0xe2811001,0xeafffffa};
    image=calloc(1,ROM_WINDOW);
    main_ram=calloc(1,128*MIB);
    video=calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=watch_ram=1;
    arm_reset(CPUModel_SA110);
    cp_count=32;
    main_ram[0]=main_ram[VECTOR89>>20]=(RAM+2*MIB)|0xc02;
    main_ram[ROM89>>20]=0xc02;
    main_ram[START89>>20]=main_ram[ALIAS89>>20]=(RAM+MIB)|0xc02;
    main_ram[(2*MIB+8)/4]=0xe59ff3f0; // LDR pc,[pc,#1008] in the next 1 KiB grant
    for (unsigned i=0;i<2;i++) {
        uint32_t *handler=image+(0x1000+i*1024)/4;
        handler[0]=i ? 0xe2844001 : 0xe2833001;
        handler[1]=0xe14f5000; // MRS r5,SPSR
        handler[2]=0xe1b0f00e; // MOVS pc,lr
    }
    memcpy(main_ram+(MIB+START89%MIB)/4,caller,sizeof caller);
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
#ifdef RPC_DISPATCH89
    rpc_profile79=rpc_profile80=1;
    rpc_count79_begin(0);
#endif
    for (unsigned stream=0;stream<2;stream++)
        for (unsigned mode=0;mode<=16;mode+=16) {
            trial89(mode,1,stream);
            trial89(mode,0,stream);
        }
#ifdef RPC_DISPATCH89
    rpc_count79_end(0,1);
#endif
    printf("PASS: %u desktop pairs, live alias and vectors, resets, held IRQ, stream digest=%08x\n",
           4*SLICES89,digest89);
    free(image); free(main_ram); free(video);
    return 0;
}
