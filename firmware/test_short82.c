// SPDX-License-Identifier: GPL-2.0-only
// Vary the budget at one hot 24-op target. No branch or jump in its
// final scalar tail, so the shorter forms have an observable cost.
#define main firmware_main
#include "icebird.c"
#undef main

enum { START82=0x03800000, RAM82=0x02100000, ALIAS82=0x02200000,
       DATA82=0x02800000, SHORT_ROUNDS=96, PATHS82=4 };
static unsigned pairs, native_words, partial_words, digest;
static const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
static unsigned offset82(unsigned path) { return path*4096+1024; }
static void target82(unsigned path)
{
    uint32_t *p=(path==2 ? main_ram+MIB/4 : image)+offset82(path)/4;
    for (unsigned i=200;i>1;--i) p[-(int)i]=0xe28bb001; // ADD r11,r11,#1
    p[-1]=path==1 ? 0xe121f009 : 0xe1a0f00a; // MSR CPSR_c,r9 or MOV pc,r10
    const uint32_t code[24]={
        0x20833001, 0x30244003, 0xe2900001, 0xe0b11002, // ADDCS EORCC ADDS ADCS
        0xe0a55003, 0xe2966001, 0xe0a77006, 0xe0322067, // EORS RRX
        0xe0b11003, 0xe0233004, 0x12844007, 0xe0b55006,
        0xe0a66001, 0xe0b77002, 0xe0222001, 0x40866000,
        0xe2977001, 0xe0b33007, 0xe0255002, 0xe0844002,
        0xe0311005, 0xe0a66004, 0xe2877003, 0xe1a0f00a
    };
    memcpy(p,code,sizeof code);
    if (path==3) {
        p[8]=0xe5982000;   // LDR r2,[r8]
        p[10]=0xe5881004;  // STR r1,[r8,#4]
        p[13]=0xe5983400;  // LDR r3,[r8,#1024]
    }
}

static void trial82(unsigned path,unsigned mode,unsigned round,unsigned left)
{
    uint32_t dest=(path==2 ? RAM82 : START82)+offset82(path);
    uint32_t *ram=main_ram+2*MIB/4;
    struct state82 { ARMState cpu; unsigned pc,op,priv,word; } want={0};
    for (unsigned fast=0;fast<2;fast++) {
        unsigned held=path!=1 && (round&16)!=0;
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned i=0;i<8;i++) arm.reg[i]=(round+i)*0x31415927u+left;
        arm.reg[8]=DATA82;
        arm.reg[9]=mode|0xc0;
        arm.reg[10]=dest;
        arm.reg[11]=0;
        arm.reg[15]=(dest-4*(200-left)+8)|(mode&16 ? round&3 : 0x0c000000|mode);
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(round&15)<<28;
        bank_a.mask=bank_a.status=held ? 0x20 : 0;
        sync_lines();
        ram[0]=round; ram[1]=0x12345678; ram[256]=~left;
        if (path==3 && (round&1))
            rpc_entry(DATA82+((round&2)?1024:0),(round&4)?2:1)->tag=0;
        unsigned before=rpc_batch.translated, old=rpc_batch.partial_steps;
        unsigned long long prior=steps;
        if (arm_exec()!=200 || steps-prior!=200 || arm.mode!=mode || arm.event!=held ||
            PC!=dest+4*(left%24) || current!=dest+4*(left-1) || arm.reg[11]!=199-left)
            fatal("Short82 boundary path=%u mode=%x left=%u round=%u pc=%08x\n",
                  path,mode,left,round,PC);
        struct state82 now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode,.word=ram[1]};
        if (!fast) {
            if (rpc_batch.translated!=before) fatal("Native reference\n");
            want=now;
        } else {
            if (memcmp(&now.cpu,&want.cpu,sizeof arm) || now.pc!=want.pc ||
                now.op!=want.op || now.priv!=want.priv || now.word!=want.word)
                fatal("Short82 mismatch path=%u mode=%x left=%u round=%u\n",path,mode,left,round);
            native_words+=rpc_batch.translated-before;
            unsigned taken=rpc_batch.partial_steps-old;
            partial_words+=taken;
            for (unsigned r=0;r<17;r++) digest=digest*33+arm.reg[r];
            digest=digest*33+last_op+current+ram[1];
        }
    }
    ++pairs;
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
    main_ram[START82>>20]=0xc02;
    main_ram[RAM82>>20]=main_ram[ALIAS82>>20]=(RAM+MIB)|0xc02;
    main_ram[DATA82>>20]=(RAM+2*MIB)|0xc02;
    for (unsigned path=0;path<PATHS82;path++) target82(path);
    watch_ram=1;
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
#ifdef RPC_V81
    rpc_profile80=1;
    rpc_count79_begin(0);
#endif
    for (unsigned k=0;k<4;k++)
        for (unsigned path=0;path<PATHS82;path++)
            for (unsigned i=0;i<SHORT_ROUNDS;i++) {
                if (path==2 && (i==32 || i==64)) {
                    // Edit only the longer copy's suffix through an alias.
                    rpc_write32(ALIAS82+offset82(2)+4*(i==32?11:15),0xe2944000+4*k+i);
                }
                for (unsigned left=0;left<=24;left++) trial82(path,modes[k],i,left);
            }
#ifdef RPC_V81
    rpc_count79_end(0,1);
#endif
    printf("Short trial native=%u partial_steps=%u digest=%08x\n",
           native_words,partial_words,digest);
#if defined(RPC_V82) && !defined(RPC_NO_SHORT82)
    if (rpc_exits81.short_words!=partial_words ||
        !rpc_exits81.cuts12 || !rpc_exits81.cuts16 ||
        rpc_exits81.extended<12*rpc_exits81.cuts12+16*rpc_exits81.cuts16 ||
        rpc_exits81.extended>15*rpc_exits81.cuts12+19*rpc_exits81.cuts16)
        fatal("Short form accounting mismatch\n");
#endif
    printf("PASS: %u paired short windows, 0..24 words, IRQ, predicate, fifth operand, alias, grants\n",pairs);
    free(image); free(main_ram); free(video);
    return 0;
}
