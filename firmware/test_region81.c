// SPDX-License-Identifier: GPL-2.0-only
// Compare the native JIT and live interpreter on the same ROM-free
// slices. This source also runs unchanged on the 79 and 80 compilers.
#define main firmware_main
#include "icebird.c"
#undef main
#include <sys/wait.h>

enum {
    ROM81=0x03800000, DATA81=0x02800000, ALIAS81=0x02a00000,
};
enum {
    LOAD81, BYTE81, CARRY81, PRESSURE81, BADSTEP81, BADBASE81, PRED81,
    PATHS81, WARM81=64, RUNS81=WARM81+200
};
static unsigned pairs81, retired81, digest81;

static void program81(uint32_t *p,unsigned kind)
{
    // Vary the budget at entry by executing a prefix of 0..199 NOPs.
    for (unsigned i=0;i<200;++i) p[i]=0xe1a00000;
    p+=200;
    p[0]=0xe4903004; // LDR r3,[r0],#4
    p[1]=0xe0822003; // ADD r2,r2,r3
    p[2]=0xe2511001; // SUBS r1,r1,#1
    p[3]=0x1afffffb; // BNE loop
    p[4]=0xe28cc001; // ADD r12,r12,#1
    p[5]=0xeafffffd; // B tail
    switch (kind) {
    case BYTE81:
        p[0]=0xe4d03001; // LDRB r3,[r0],#1
        break;
    case CARRY81:
        p[1]=0xe0a22003; // ADC r2,r2,r3: preserve incoming NZCV
        p[2]=0x20811000; // ADDCS r1,r1,r0: consume updated base
        p[3]=0xeafffffb;
        break;
    case PRESSURE81:
        // Six resident registers. Read Rn before and after the load,
        // chaining the previous lap's C through a pointer boundary.
        p[0]=0xe0b44000; // ADCS r4,r4,r0
        p[1]=0xe4d03001; // LDRB r3,[r0],#1
        p[2]=0xe0b22003; // ADCS r2,r2,r3
        p[3]=0x20855000; // ADDCS r5,r5,r0
        p[4]=0xe0a11004; // ADC r1,r1,r4
        p[5]=0xeafffff9; // B loop
        break;
    case BADSTEP81: p[0]=0xe4903008; break; // stride can skip offset 0
    case BADBASE81: p[1]=0xe2800004; break; // second write to Rn
    case PRED81: p[0]=0x14903004; break; // conditional LDRNE
    }
}

static void trial81(unsigned mode,unsigned kind,unsigned i)
{
    static const unsigned counts[]={200,1,200,2,49,50,51,0};
    struct result81 { ARMState cpu; unsigned pc,op,priv,psr; } want={0};
    unsigned skip=i<WARM81 ? 0 : i-WARM81;
    unsigned start=ROM81+4096*kind+4*(200-skip), irq=(i>>3)&1;
    unsigned bank=(i>>4)&1, width=kind==BYTE81 || kind==PRESSURE81 ? 1:4;
    unsigned end=(i&16) ? MIB : 1024;
    unsigned off=end-width*(1+(i/4)%11);
    if (i&4) off+=i&(width-1); // unaligned words require SA-110 rotation
    if (!i) off=128;
    unsigned addr=DATA81+off;
    for (unsigned fast=0;fast<2;fast++) {
        rpc_batch.reference=!fast;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        for (unsigned r=0;r<15;r++) arm.reg[r]=(i*29+r)*0x31415927u;
        arm.reg[0]=addr;
        arm.reg[1]=counts[i&7];
        arm.reg[15]=(start+8)|(mode&16 ? i&3 : (0x0c000000|mode));
        arm.reg[16]=0xc0|mode;
        arm.reg[cpsr]|=(i>>2)<<28;
        bank_a.mask=bank_a.status=irq ? 0x20 : 0;
        sync_lines();
        if (!(i&15)) {
            // Alternating physical banks followed by a non-contiguous
            // read-only user section. A stale host pointer reads poison.
            main_ram[DATA81>>20]=(RAM+(2+bank)*MIB)|0xc02;
            main_ram[(DATA81>>20)+1]=(RAM+6*MIB)|0x802;
            cp15_write(0xee080f17,0);
        }
        rpc_read32(addr&~3u);
        rpc_read32(DATA81+end);
        rpc_write32(ALIAS81+bank*MIB+(off&~3u),0x51af394bu*(1+i));
        if (i&8) rpc_entry(addr,1)->tag=0;
        unsigned native=rpc_batch.translated, irqs=irq_entries;
        unsigned long long prior=steps;
        if (arm_exec()!=200 || steps-prior!=200 || irq_entries!=irqs ||
            arm.event!=irq || arm.mode!=mode)
            fatal("Slice mode=%x path=%u i=%u fast=%u\n",mode,kind,i,fast);
        struct result81 now={.cpu=arm,.pc=current,.op=last_op,.priv=memmode,.psr=cpsr};
        if (!fast) {
            if (native!=rpc_batch.translated) fatal("Native reference\n");
            want=now;
        } else {
            retired81+=rpc_batch.translated-native;
            if (memcmp(&now.cpu,&want.cpu,sizeof arm) || now.pc!=want.pc ||
                now.op!=want.op || now.priv!=want.priv || now.psr!=want.psr)
                fatal("Indexed mode=%x path=%u i=%u pc=%08x/%08x op=%08x/%08x R0=%08x/%08x R15=%08x/%08x\n",
                      mode,kind,i,now.pc,want.pc,now.op,want.op,arm.reg[0],want.cpu.reg[0],
                      arm.reg[15],want.cpu.reg[15]);
            for (unsigned r=0;r<17;r++) digest81=digest81*31+arm.reg[r];
        }
    }
    ++pairs81;
}

// The firmware deliberately terminates on an unhandled permission
// fault. Verify the *precise* guest fault from a disposable child.
static void check_fault81(void)
{
    if (sysreg[5]!=15 || sysreg[6]!=DATA81+1024 || arm.reg[0]!=DATA81+1024)
        _exit(20);
}

static void deny81(unsigned mode,unsigned kind,unsigned native)
{
    fflush(NULL);
    pid_t pid=fork();
    if (pid<0) fatal("Cannot fork permission test\n");
    if (!pid) {
        if (!freopen("/dev/null","w",stderr)) _exit(21);
        rpc_batch.reference=!native;
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        arm.reg[0]=DATA81+1024-(kind==BYTE81 ? 1:4);
        arm.reg[1]=200;
        arm.reg[15]=(ROM81+4096*kind+4*200+8)|(mode&16 ? 0 : 0x0c000000);
        arm.reg[16]=0xc0|mode;
        bank_a.mask=bank_a.status=0;
        sync_lines();
        // Same physical 4 KiB page, AP3 in Q0 then AP1 in Q1.
        main_ram[DATA81>>20]=(RAM+0x8000)|1;
        main_ram[0x8000/4]=(RAM+2*MIB)|0x72;
        cp15_write(0xee080f17,0);
        rpc_read32(DATA81+1020);
        sysreg[5]=sysreg[6]=0;
        if (atexit(check_fault81)) _exit(22);
        arm_exec();
        _exit(23); // an unchecked read escaped the first quarter
    }
    int status=0;
    if (waitpid(pid,&status,0)!=pid || !WIFEXITED(status) || WEXITSTATUS(status)!=3)
        fatal("Permission boundary mode=%x path=%u native=%u status=%x\n",
              mode,kind,native,status);
}

int main(void)
{
    static const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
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
    main_ram[ROM81>>20]=0xc02;
    for (unsigned b=0;b<2;b++) main_ram[(ALIAS81>>20)+b]=(RAM+(2+b)*MIB)|0xc02;
    for (unsigned i=2*MIB/4;i<7*MIB/4;i++) main_ram[i]=i*0x85ebca6bu;
    for (unsigned k=0;k<PATHS81;k++) program81(image+1024*k,k);
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    rpc_profile79=getenv("RISCPC_PROFILE79")!=NULL;
    unsigned indexed=0;
    for (unsigned stream=0;stream<2;stream++) {
        rpc_stream_mode(stream);
        for (unsigned m=0;m<4;m++)
            for (unsigned k=0;k<PATHS81;k++) {
                for (unsigned i=0;i<RUNS81;i++) trial81(modes[m],k,i);
#if defined(RPC_V81) && !defined(RPC_NO_INDEX81)
                if ((!m && !stream && k<BADSTEP81 && rpc_indexed81==indexed) ||
                    (k>=BADSTEP81 && rpc_indexed81!=indexed))
                    fatal("Unexpected indexed selection path=%u before=%u after=%u\n",
                          k,indexed,rpc_indexed81);
                indexed=rpc_indexed81;
#endif
            }
    }
    for (unsigned i=0;i<16;++i) trial81(USER,LOAD81,2);
    for (unsigned m=0;m<2;m++)
        for (unsigned k=LOAD81;k<=BYTE81;k++)
            for (unsigned fast=0;fast<2;fast++) deny81(USER|(m<<4),k,fast);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (!retired81) fatal("No native region code\n");
#endif
#if defined(RPC_V81) && !defined(RPC_NO_INDEX81)
    if (rpc_profile79) {
        if (!rpc_counts79.reads || !rpc_counts79.fall ||
            rpc_counts79.fall+rpc_counts79.boundary>rpc_counts79.entries ||
            rpc_counts79.indexed_laps>rpc_counts79.laps || rpc_counts79.words>retired81)
            fatal("Invalid indexed profile\n");
        // Fifty full laps. The first ends at the quarter boundary,
        // the next 49 retire against the second primary data grant.
        rpc_counts79=(struct rpc_count79){.boundary=0xffffffff,.indexed_laps=0xffffffff};
        unsigned keep=digest81, before=retired81;
        trial81(USER,LOAD81,2);
        digest81=keep;
        retired81=before;
        --pairs81;
        if (rpc_counts79.entries!=2 || rpc_counts79.words!=200 || rpc_counts79.fall ||
            rpc_counts79.boundary!=0x100000000ULL || rpc_counts79.indexed_laps!=0x100000031ULL)
            fatal("Indexed exact entries=%llu words=%llu fall=%llu boundaries=%llu laps=%llu\n",
                  rpc_counts79.entries,rpc_counts79.words,rpc_counts79.fall,
                  rpc_counts79.boundary,rpc_counts79.indexed_laps);
    } else if (rpc_counts79.boundary || rpc_counts79.indexed_laps)
        fatal("Unexpected indexed counters in regular build\n");
#endif
    printf("PASS: %u indexed pairs, 8 permission faults, native=%u indexed=%u digest=%08x\n",
           pairs81,retired81,indexed,digest81);
    free(image); free(main_ram); free(video);
    return 0;
}
