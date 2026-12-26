// SPDX-License-Identifier: GPL-2.0-only
// Differential test for register-resident loops and their short forms.
// Run exactly the same ROM on the previous JIT, the new one and the
// interpreter. No host instruction addresses or generated code assumed.
#define main firmware_main
#include "icebird.c"
#undef main

enum {
    ROM79=0x03800000, DATA79=0x02800000, ALIAS79=0x02a00000,
};
enum {
    SKIPS79=42, MUL79=SKIPS79, MLA79, WIDE79, ACC79, LEAF79, PC79,
    WORD79, BYTE79, BACK79, EARLY_FLAGS79, FIXED79, PATHS79, RUNS79=128
};
static unsigned pairs79, retired79, digest79;

static uint32_t branch79(unsigned cond,unsigned from,unsigned to)
{
    return (cond<<28)|0x0a000000|((to-from-2)&0xffffff);
}

static unsigned program79(uint32_t *p,unsigned kind)
{
    if (kind<SKIPS79) {
        unsigned skip=1+kind/14;
        p[0]=branch79(kind%14,0,1+skip);
        for (unsigned r=1;r<skip;r++) p[r]=0xe0a11060; // ADC r1,r1,r0,RRX
        p[skip]=0xe0910211; // ADDS r0,r1,r1,LSL r2
        p[skip+1]=0xe0b33000; // ADCS r3,r3,r0
        p[skip+2]=branch79(14,skip+2,0);
        return skip+3;
    }
    p[0]=0xe0a11060;
    switch (kind) {
    case MUL79:  p[1]=0xe0100291; break; // MULS r0,r1,r2
    case MLA79:  p[1]=0x10303291; break; // MLANES r0,r1,r2,r3
    case WIDE79: p[1]=0xe0943291; break; // UMULLS r3,r4,r1,r2
    case ACC79:  p[1]=0x30f43291; break; // SMLALCCS r3,r4,r1,r2
    case PC79:
        p[0]=0xe034400f; // EORS r4,r4,pc
        p[1]=0x1083306f; // ADDNE r3,r3,pc,RRX
        p[2]=0xe2500001;
        p[3]=branch79(1,3,0);
        p[4]=branch79(14,4,0);
        return 4;
    case LEAF79:
        p[0]=0xe0911000; // ADDS r1,r1,r0
        p[1]=branch79(14,1,87)|0x01000000;
        p[2]=0xe020000e; // EOR r0,r0,lr
        p[3]=branch79(14,3,0);
        p[87]=0xe093300f; // ADDS r3,r3,pc
        p[88]=0xe1a0f00e;
        return 4;
    case WORD79:
    case BYTE79:
        p[0]=kind==WORD79 ? 0xe5972000 : 0xe5572005;
        p[1]=branch79(0,1,3);
        p[2]=0xe0933002;
        p[3]=0xe0855004;
        p[4]=branch79(14,4,0);
        return 5;
    case BACK79:
        p[1]=0xe0910003;
        p[2]=0xe1a0f009;
        for (unsigned k=64;k<=320;k+=256) {
            p[k]=0xe28cc000|(k==64 ? 1:7);
            p[k+1]=branch79(14,k+1,k);
        }
        return 3;
    case EARLY_FLAGS79: // Rejected fold: first skipped word kills NZCV.
        p[0]=branch79(0,0,3);
        p[1]=0xe2500001;
        p[2]=0xe0a11060;
        break;
    case FIXED79:
        p[0]=0xe2800001;
        p[1]=0xe2811003;
        p[2]=0xe2822004;
        p[3]=branch79(14,3,0);
        return 4;
    }
    p[2]=0xe0933000;
    p[3]=0xe0a11004;
    p[4]=branch79(14,4,0);
    return 5;
}

static void trial79(unsigned mode,unsigned kind,unsigned length,unsigned i)
{
    static const unsigned shifts[]={0,1,31,32,33,63,255,256};
    struct result79 { ARMState cpu; unsigned pc,op,priv,psr; } want={0};
    unsigned start=ROM79+4096*kind, entry=i<16 ? 0 : (i/4)%length;
    unsigned irq=(i>>3)&1, low=i&3;
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned r=0;r<15;r++) arm.reg[r]=(i*29+r)*0x31415927u;
        if (kind>=SKIPS79) arm.reg[0]=i%73;
        arm.reg[2]=shifts[(i/4)%8];
        unsigned target=(i&4) ? 320 : 64;
        if (kind==BACK79 && (i<32 || (i&16))) target=0;
        arm.reg[9]=(start+4*target)|((i>>2)&3);
        if (kind==BACK79 && entry>1) arm.reg[8]=arm.reg[9];
        arm.reg[15]=(start+4*entry+8)|(mode&16 ? low : (0x0c000000|mode));
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(i>>2)<<28;
        bank_a.mask=bank_a.status=irq ? 0x20 : 0;
        sync_lines();
        if (kind==WORD79 || kind==BYTE79) {
            unsigned bank=(i>>4)&1, off=4*((i*73)&511)+(i&4 ? low : 0);
            unsigned addr=DATA79+off;
            if (!(i&15)) {
                main_ram[DATA79>>20]=(RAM+(2+bank)*MIB)|0xc02;
                cp15_write(0xee080f17,0);
            }
            // Warm the primary grant, write through its physical alias,
            // then revoke some entries. Keep both banks independently marked.
            rpc_read32(addr&~3u);
            rpc_write32(ALIAS79+bank*MIB+(off&~3u),0x51af394bu*(1+i));
            if (i&8) rpc_entry(addr,1)->tag=0;
            arm.reg[7]=addr+(kind==BYTE79 ? 5 : 0);
        }
        unsigned native=rpc_batch.translated, irqs=irq_entries;
        unsigned long long prior=steps;
        if (arm_exec()!=200 || steps-prior!=200 || irq_entries!=irqs ||
            arm.event!=irq || arm.mode!=mode)
            fatal("Region boundary mode=%x path=%u i=%u fast=%u\n",mode,kind,i,fast);
        struct result79 now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode,.psr=cpsr};
        if (!fast) {
            if (native!=rpc_batch.translated) fatal("Region native reference\n");
            want=now;
        } else {
            retired79+=rpc_batch.translated-native;
            if (memcmp(&now.cpu,&want.cpu,sizeof arm) || now.pc!=want.pc ||
                now.op!=want.op || now.priv!=want.priv || now.psr!=want.psr)
                fatal("Region mode=%x path=%u entry=%u i=%u pc=%08x/%08x op=%08x/%08x R15=%08x/%08x\n",
                      mode,kind,entry,i,now.pc,want.pc,now.op,want.op,arm.reg[15],want.cpu.reg[15]);
            for (unsigned r=0;r<17;r++) digest79=digest79*31+arm.reg[r];
        }
    }
    ++pairs79;
}

int main(void)
{
    static const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    unsigned lengths[PATHS79];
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
    main_ram[ROM79>>20]=0xc02;
    for (unsigned b=0;b<2;b++) main_ram[(ALIAS79>>20)+b]=(RAM+(2+b)*MIB)|0xc02;
    for (unsigned k=0;k<PATHS79;k++) lengths[k]=program79(image+1024*k,k);
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
#if defined(RPC_PATH79) && !defined(RPC_BASE78)
    rpc_profile79=getenv("RISCPC_PROFILE79")!=NULL;
#endif
    for (unsigned stream=0;stream<2;stream++) {
        rpc_stream_mode(stream);
        for (unsigned m=0;m<4;m++)
            for (unsigned k=0;k<PATHS79;k++)
                for (unsigned i=0;i<RUNS79;i++) trial79(modes[m],k,lengths[k],i);
    }
    for (unsigned i=0;i<16;++i) trial79(USER,FIXED79,4,0);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!retired79) fatal("No native region code\n");
#endif
#if defined(RPC_PATH79) && !defined(RPC_BASE78)
    if (!rpc_joins79 || !rpc_products79 || !rpc_calls79)
        fatal("Missing joined paths %u products %u calls %u\n",rpc_joins79,rpc_products79,rpc_calls79);
    if (rpc_profile79) {
        if (!rpc_counts79.reads || !rpc_counts79.targets || !rpc_counts79.fall ||
            rpc_counts79.words>retired79 || rpc_counts79.fall>rpc_counts79.entries)
            fatal("Missing or invalid meter %llu %llu %llu %llu %u\n",
                  rpc_counts79.reads,rpc_counts79.targets,rpc_counts79.fall,rpc_counts79.words,retired79);
        // Trained four-word loop, no pending event. Check carries on
        // every counter, exactly 50 complete laps in a 200-word slice.

        rpc_counts79=(struct rpc_count79){.entries=0xffffffff,.laps=0xffffffff,.words=0xffffffff};
        unsigned keep=digest79;
        trial79(USER,FIXED79,4,0);
        digest79=keep;
        --pairs79;
        if (rpc_counts79.entries!=0x100000000ULL || rpc_counts79.laps!=0x100000031ULL ||
            rpc_counts79.words!=0x1000000c7ULL || rpc_counts79.fall)
            fatal("Exact loop accounting %llu %llu %llu\n",
                  rpc_counts79.entries,rpc_counts79.laps,rpc_counts79.words);
    } else if (rpc_counts79.entries || rpc_counts79.reads || rpc_counts79.targets)
        fatal("Unexpected counters in regular build\n");
#endif
    printf("PASS: %u path pairs digest=%08x\n",pairs79,digest79);
    free(image); free(main_ram); free(video);
    return 0;
}
