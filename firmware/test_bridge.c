// SPDX-License-Identifier: GPL-2.0-only
// A 200-step slice ends at every phase of both the nine-step load loop
// and the eleven-step SWI/return loop. Keep the whole CPU including the
// inactive register banks and the last retired fetch in the comparison.
#define main firmware_main
#include "icebird.c"
#undef main

enum { WORD, BYTE, RETURN, WINDOWS=198, READ=0x03801000, CALL=0x03802000,
       SVC=0x02100080, CODE_ALIAS=0x02200080, DATA=0x028003fc,
       DATA_ALIAS=0x029003fc, CONFLICT=0x41000 };
static struct bridge_state {
    ARMState cpu;
    uint32_t pc,op,priv,calls;
} expected[WINDOWS];

// Replace the actual tail through a writable alias. All five forms read
// the same three words. The fifth loads the SVC stack pointer itself,
// which must be banked before exposing the original user stack pointer.
static void frame(unsigned j)
{
    static const uint32_t op[]={
        0xe8fd8024, // LDMIA sp!,{r2,r5,pc}^
        0xe9fd8024, // LDMIB sp!,{r2,r5,pc}^
        0xe87d8024, // LDMDA sp!,{r2,r5,pc}^
        0xe97d8024, // LDMDB sp!,{r2,r5,pc}^
        0xe8d8a004  // LDMIA r8,{r2,sp,pc}^
    };
    static const int offset[]={0,-4,8,12,0};
    unsigned group=j/11, kind=group%5;
    // End exactly on the grant boundary or straddle it. Exercise
    // unaligned base writeback even though the LDM reads aligned words.
    unsigned first=DATA-8+((group%3)==2 ? 4 : 0);
    if (!(j%11)) {
        arm.reg[8]=first+offset[kind]+(group&1);
        rpc_write32(CODE_ALIAS+12,op[kind]);
    }
    unsigned alias=first+(DATA_ALIAS-DATA);
    rpc_write32(alias,0x76543210u+j);
    rpc_write32(alias+4,0xabcd0000u+j);
    rpc_write32(alias+8,CALL+8);
    if (!(j%4)) rpc_entry(first,1)->tag=0;
}

static void bridge(unsigned kind,unsigned mode)
{
    const unsigned path[]={CALL,CALL+4,8,SVC,SVC+4,SVC+8,SVC+12,
                           CALL+8,CALL+12,CALL+16,CALL+20};
    unsigned start=kind==RETURN ? CALL : READ+kind*1024;
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        arm.reg[0]=kind==RETURN ? 0x12345679 : 0;
        arm.reg[8]=DATA;
        arm.reg[9]=DATA+CONFLICT;
        arm.reg[11]=start;
        arm.reg[13]=0x12345000;
        arm.reg[15]=(start+8) | (mode&16 ? 0 : 0x0c000000);
        arm.reg[16]=0xc0|mode;
        swi_entries=32;
        unsigned native=rpc_batch.translated;
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_GUARD_HANDOFF)
        unsigned loads=rpc_batch.direct_loads, pops=rpc_batch.direct_ldm;
#endif
        for (unsigned j=0;j<WINDOWS;j++) {
            if (kind==RETURN) frame(j);
            else {
                // Force a real cold load on both one- and two-way builds.
                // Keep the remaining iterations hot to exercise reuse.
                rpc_write32(DATA_ALIAS,0xfe124700u+j*0x01010101u);
                rpc_write32(DATA_ALIAS+CONFLICT,0xaade0123u-j);
                if (!(j%4)) {
                    rpc_entry(DATA,1)->tag=0;
#ifdef RPC_READ_WAY
                    rpc_entry(DATA,RPC_READ_WAY)->tag=0;
#endif
                }
            }
            unsigned long long before=steps;
            unsigned n=(j+1)*200;
            unsigned next=kind==RETURN ? path[n%11] : start+4*(n%9);
            unsigned last=kind==RETURN ? path[(n-1)%11] : start+4*((n-1)%9);
            if (arm_exec()!=200 || steps-before!=200 || arm.event || PC!=next || current!=last)
                fatal("Bridge boundary kind=%u mode=%u fast=%u window=%u PC=%x last=%x\n",
                      kind,mode,fast,j,PC,current);
            struct bridge_state now={.pc=current,.op=last_op,.priv=memmode,.calls=swi_entries-32};
            memcpy(&now.cpu,&arm,sizeof arm);
            if (!fast) expected[j]=now;
            else if (memcmp(&now,expected+j,sizeof now))
                fatal("Bridge mismatch kind=%u mode=%u window=%u PC=%x op=%x\n",
                      kind,mode,j,current,last_op);
        }
        if (arm.mode!=mode || arm.reg[13]!=0x12345000 ||
            (kind==RETURN ? (arm.reg[6]!=3600 || swi_entries-32!=3600) :
                            (arm.reg[0]!=4400 || arm.reg[7]!=4400)))
            fatal("Incomplete bridge laps kind=%u mode=%u\n",kind,mode);
        if (!fast && rpc_batch.translated!=native) fatal("Native reference execution\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_GUARD_HANDOFF)
        if (fast && (kind==RETURN ? rpc_batch.direct_ldm==pops : rpc_batch.direct_loads==loads))
            fatal("Missing direct handoff kind=%u mode=%u\n",kind,mode);
#endif
    }
}

int main(void)
{
    const uint32_t loads[]={
        0xe2800001,0xe0911000, // ADD r0,r0,#1, ADDS r1,r1,r0
        0xe5982001,0xe0a33002, // LDR r2,[r8,#1], ADC r3,r3,r2
        0xe5994000,0xe0255004, // LDR r4,[r9], EOR r5,r5,r4
        0xe0a66005,0xe2877001, // ADC r6,r6,r5, ADD r7,r7,#1
        0xe1a0f00b             // MOV pc,r11
    }, caller[]={
        0xe1b000e0,0xef020042, // MOVS r0,r0,ROR #1, SWI
        0xe0a11002,0xe0233005, // ADC r1,r1,r2, EOR r3,r3,r5
        0xe084400d,0xe1a0f00b  // ADD r4,r4,sp, MOV pc,r11
    }, handler[]={
        0xe1a0d008,0xe2866001, // MOV sp,r8, ADD r6,r6,#1
        0xe1500000             // CMP r0,r0 before the live LDM^
    };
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
    main_ram[0]=main_ram[CALL>>20]=0xc02;
    main_ram[SVC>>20]=main_ram[CODE_ALIAS>>20]=(RAM+MIB)|0xc02;
    main_ram[DATA>>20]=main_ram[DATA_ALIAS>>20]=(RAM+2*MIB)|0xc02;
    image[2]=0xe59ff0f0; // LDR pc,[pc,#0xf0]
    image[0x100/4]=SVC;
    memcpy(main_ram+(MIB+SVC%MIB)/4,handler,sizeof handler);
    memcpy(image+(CALL%MIB)/4,caller,sizeof caller);
    for (unsigned i=0;i<2;++i) {
        uint32_t *p=image+(READ%MIB)/4+i*256;
        memcpy(p,loads,sizeof loads);
        if (i) p[2]=0xe5d82003; // LDRB r2,[r8,#3]
    }
    watch_ram=1;
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    if (rpc_entry(DATA,1)!=rpc_entry(DATA+CONFLICT,1)) fatal("Missing tag collision\n");
    for (unsigned kind=WORD;kind<=RETURN;++kind) {
        bridge(kind,USER);
        bridge(kind,16|USER);
    }
    puts("PASS: 1188 paired bridge windows, LDR/B misses, SVC32 LDM^ aliases and 26/32-bit returns");
    free(image); free(main_ram); free(video);
    return 0;
}
