// SPDX-License-Identifier: GPL-2.0-only
// One hot 26-bit program, shared by USER and SVC at identical addresses.
// Two laps take 29 steps so every exit eventually ends a 200-step window.
#define main firmware_main
#include "icebird.c"
#undef main

enum { START=0x03800000, LOAD_PC=START+1024, LAND=START+2048,
       FRAME=0x028003f8, MIRROR=0x029003f8, WINDOWS=128 };
static struct sample {
    uint32_t regs[17], pc, op, mode, privilege;
} expected[WINDOWS];

static void trial(unsigned scalar,unsigned mode,unsigned change)
{
    rpc_batch.reference=scalar;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    arm.reg[8]=FRAME;
    arm.reg[10]=LOAD_PC|0xa4000003; // N,C,F,SVC
    arm.reg[11]=LOAD_PC|0x48000000|(change==1 ? USER : SUPERVISOR);
    arm.reg[12]=FRAME+1020;
    arm.reg[15]=(START+8)|0x0c000000|mode;
    unsigned native=rpc_batch.translated;
    for (unsigned j=0;j<WINDOWS;++j) {
        // Both stacks end at a grant boundary. Change the data and the
        // saved flags through a second VA without changing the instructions.
        if (!(j%8)) {
            uint32_t flags=(j&8) ? 0x80000000u : 0x10000000u;
            rpc_write32(MIRROR,0x76543210u+j);
            rpc_write32(MIRROR+4,LAND|flags|0x08000003);
            rpc_write32(MIRROR+1020,0x11223344u-j);
            rpc_write32(MIRROR+1024,0xaabbccddu+j);
            rpc_write32(MIRROR+1028,LAND|(flags^0x90000000u)|0x04000000|(change==2 ? USER : SUPERVISOR));
        }
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps!=before+200 || arm.event ||
            arm.mode!=(change ? USER : mode) ||
            (!mode && (arm.reg[15]&0x0c000003)!=0x0c000000))
            fatal("Return boundary mode=%u change=%u window=%u\n",mode,change,j);
        struct sample now={.pc=current,.op=last_op,.mode=arm.mode,.privilege=memmode};
        memcpy(now.regs,arm.reg,sizeof now.regs);
        if (scalar) expected[j]=now;
        else if (memcmp(&now,expected+j,sizeof now))
            fatal("Return mismatch mode=%u change=%u window=%u PC/op=%08x/%08x R15 expected=%08x got=%08x\n",
                  mode,change,j,current,last_op,expected[j].regs[15],arm.reg[15]);
    }
    if (arm.reg[0]!=1766 || arm.reg[1]!=883 || arm.reg[2]!=883 || arm.reg[7]<800 ||
        arm.reg[13]<800 || !arm.reg[4] || !arm.reg[5] || !arm.reg[6])
        fatal("Both return paths must run\n");
    if (scalar && rpc_batch.translated!=native) fatal("Native reference execution\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!scalar && rpc_batch.translated-native<WINDOWS*20u) fatal("No hot return code\n");
#endif
}

// Nine instructions per lap, with each return on its own grant. Warm the
// very same code in all four modes before deliberately changing banks or
// taking an IRQ on a return. The base is unaligned, and the saved PC is
// the last word of the grant. The scalar path is RPCEmu's original LDM^.
enum { STABLE, SWITCH, IRQ_MOVS, IRQ_LDM, IRQ_HELD };
static void returns(unsigned variant,unsigned mode,unsigned kind)
{
    enum { RUNS=90 };
    struct snapshot { ARMState cpu; uint32_t pc, op, priv, irqs; };
    static struct snapshot ref[RUNS];
    unsigned base=START+0x2000+variant*0x1000;
    unsigned pre=(variant>>1)&1, up=variant&1, span=variant==4 ? 4 : 12;
    unsigned first=FRAME+8-span, held=kind>=IRQ_MOVS;
    unsigned windows=held ? 1 : RUNS;
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        arm.reg[9]=first+(up ? 0 : span)-(up==pre ? 4 : 0)+1;
        arm.reg[10]=base+0x400;
        arm.reg[12]=base;
        arm.reg[13]=0x1234;
        arm.reg[14]=0x5678;
        arm.reg[15]=(base+8)|0x0c000000|mode;
        arm.reg[16]=0xa0000000|mode; // stale I/F and NZCV
        bank_a.mask=bank_a.status=held ? 0x20 : 0;
        bank_b.mask=bank_f.mask=0;
        sync_lines();
        unsigned native=rpc_batch.translated, entries=irq_entries;
        for (unsigned j=0;j<windows;++j) {
            unsigned a=held ? (kind==IRQ_MOVS ? 0 : 0x0c000000) : (j&63)<<26;
            unsigned b=held ? (kind==IRQ_LDM ? 0 : 0x0c000000) : ((j^63)&63)<<26;
            unsigned saved=mode==USER ? SUPERVISOR : mode;
            arm.reg[11]=(base+0x800)|a|(kind==SWITCH ? IRQ : saved);
            rpc_write32(MIRROR-4,0x76543210u+j);
            rpc_write32(MIRROR,0x01234567u-j);
            rpc_write32(MIRROR+4,(base+0xc00)|b|saved);
            unsigned long long before=steps;
            if (arm_exec()!=200 || steps!=before+200)
                fatal("Return timing variant=%u mode=%u kind=%u window=%u\n",variant,mode,kind,j);
            struct snapshot now={.pc=current,.op=last_op,.priv=memmode,.irqs=irq_entries-entries};
            memcpy(&now.cpu,&arm,sizeof arm);
            if (!fast) memcpy(ref+j,&now,sizeof now);
            else if (memcmp(&now,ref+j,sizeof now))
                fatal("Return mismatch variant=%u mode=%u kind=%u window=%u R15=%08x/%08x\n",
                      variant,mode,kind,j,arm.reg[15],ref[j].cpu.reg[15]);
        }
        if ((!held && arm.reg[0]!=2000) ||
            irq_entries-entries!=(kind==IRQ_MOVS || kind==IRQ_LDM))
            fatal("Missing lap or IRQ variant=%u mode=%u kind=%u\n",variant,mode,kind);
        if (!fast && rpc_batch.translated!=native) fatal("Native reference execution\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        if (fast && kind==STABLE && rpc_batch.translated-native<160*windows)
            fatal("Returns stayed scalar variant=%u mode=%u native=%u\n",
                  variant,mode,rpc_batch.translated-native);
#endif
    }
    bank_a.mask=bank_a.status=0;
    sync_lines();
}


// The first operation fails its predicate until a SUBS on a previous
// lap sets Z. Its taken path must leave with prefix zero and keep every
// earlier lap, even with masked IRQ. ADCNE also checks the carry on skip.
static void return_laps(unsigned load,unsigned held)
{
    unsigned base=START+0x9000+load*1024;
    bank_a.mask=bank_a.status=held ? 0x20 : 0;
    for (unsigned n=1;n<=49;n++) {
        struct { ARMState cpu; uint32_t pc, op; } ref={0};
        for (unsigned fast=0;fast<2;fast++) {
            rpc_batch.reference=!fast;
            arm_reset(CPUModel_SA110);
            arm.reg[0]=n;
            arm.reg[8]=FRAME;
            arm.reg[11]=(base+0x100)|(held ? SUPERVISOR : 0x0c000000|IRQ);
            arm.reg[15]=(base+8)|0x0c000003;
            rpc_write32(MIRROR,0x76543210u+n);
            rpc_write32(MIRROR+4,arm.reg[11]);
            sync_lines();
            unsigned entries=irq_entries;
            if (arm_exec()!=200 || irq_entries-entries!=held || arm.reg[1]!=n-1 ||
                arm.reg[8]!=FRAME+load*8 || (!held && arm.reg[4]!=100-2*n))
                fatal("Return lap timing load=%u held=%u n=%u\n",load,held,n);
            if (!fast) {
                memcpy(&ref.cpu,&arm,sizeof arm);
                ref.pc=current;
                ref.op=last_op;
            } else if (memcmp(&ref.cpu,&arm,sizeof arm) || ref.pc!=current || ref.op!=last_op)
                fatal("Return lap mismatch load=%u held=%u n=%u\n",load,held,n);
        }
    }
    bank_a.mask=bank_a.status=0;
    sync_lines();
}

int main(void)
{
    const uint32_t branch[]={
        0xe2800001, 0xe1a09008, // ADD r0,r0,#1, MOV r9,r8
        0xe3100001, 0x01b0f00a, // TST r0,#1, MOVSEQ pc,r10
        0xe2811001, 0xe0233000, // ADD r1,r1,#1, EOR r3,r3,r0
        0xe1b0f00b              // MOVS pc,r11
    },load[]={
        0x02822001, 0xe0a33000, // ADDEQ r2,r2,#1, ADC r3,r3,r0
        0xe3100001, 0x08f98010, // TST r0,#1, LDMEQIA r9!,{r4,pc}^
        0xe1a0900c, 0xe8f98060  // MOV r9,r12, LDMIA r9!,{r5,r6,pc}^
    },land[]={
        0x42877001, 0x628dd001, // ADDMI r7,r7,#1, ADDVS r13,r13,#1
        0xe08ee009, 0xeafffdfb  // ADD r14,r14,r9, B START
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
    main_ram[START>>20]=0xc02;
    main_ram[FRAME>>20]=main_ram[MIRROR>>20]=(RAM+2*MIB)|0xc02;
    memcpy(image,branch,sizeof branch);
    memcpy(image+256,load,sizeof load);
    memcpy(image+512,land,sizeof land);
    main_ram[0]=0x00100c02;
    image[0x100018/4]=0xeafffffe; // stable IRQ vector
    for (unsigned i=0;i<5;++i) {
        uint32_t *p=image+(0x2000+i*0x1000)/4;
        p[0]=0xe1a08009; p[1]=0xe2800001; p[2]=0xe1a0f00a;
        p[256]=0xe1b0f00b; // MOVS pc,r11
        // LDMDA/IA/DB/IB r8!,{r2,r3,pc}^ or LDMDA r8!,{pc}^
        p[512]=0xe8788000|((i&3)<<23)|(i==4 ? 0 : 12);
        p[768]=0x42844001; p[769]=0x62855001; // ADDMI, ADDVS
        p[770]=0xe2a66000; p[771]=0xe1a0f00c; // ADC, MOV pc,r12
    }
    for (unsigned i=0;i<2;++i) {
        uint32_t *p=image+0x9000/4+i*256;
        p[0]=i ? 0x08f88004 : 0x01b0f00b; // LDMEQ r8!,{r2,pc}^ or MOVSEQ pc,r11
        p[1]=0x12a11000; p[2]=0xe2500001; p[3]=0xeafffffb; // ADCNE, SUBS, B
        p[64]=0xe2844001; p[65]=0xeafffffd; // ADD r4,r4,#1, B
    }
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;++i) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    for (unsigned i=0;i<4;++i) {
        unsigned mode=i ? SUPERVISOR : USER, change=i ? i-1 : 0;
        trial(1,mode,change);
        trial(0,mode,change);
    }
    puts("PASS: 512 paired windows, USER26 and SVC26 MOVS and LDM^ returns, live aliases and mode switches");
    for (unsigned i=0;i<5;++i) {
        for (unsigned mode=0;mode<4;++mode) returns(i,mode,STABLE);
        for (unsigned kind=SWITCH;kind<=IRQ_HELD;++kind) returns(i,SUPERVISOR,kind);
    }
    puts("PASS: 2265 paired windows, all 26-bit modes and LDM directions, bank switches and masked IRQ");
    for (unsigned load=0;load<2;++load)
        for (unsigned held=0;held<2;++held) return_laps(load,held);
    puts("PASS: 196 paired windows, skipped return carry, bank and IRQ exits after complete laps");
    free(image); free(main_ram); free(video);
    return 0;
}
