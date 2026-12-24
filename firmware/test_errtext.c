// SPDX-License-Identifier: GPL-2.0-only
// CLI diagnostics must not affect guest registers, data, MMIO or MMU.
#define main firmware_main
#include "icebird.c"
#undef main
#define CHECK(v) do { if (!(v)) fatal("CLI check failed line %d: %s\n",__LINE__,#v); } while (0)
enum { ENTRY=0x03800400, PAGE=0x02100000, TEXT=PAGE+0x800 };

static void reset_match(void)
{
    memset(rpc_text_prefixes,0,sizeof rpc_text_prefixes);
    rpc_text_reported=0;
}

static unsigned observe(unsigned n,uint32_t a,uint32_t b)
{
    arm.reg[0]=a;
    arm.reg[1]=b;
    ARMState cpu;
    uint32_t cp[7];
    memcpy(&cpu,&arm,sizeof arm);
    memcpy(cp,sysreg,sizeof cp);
    unsigned io=io_count;
    unsigned hits=rpc_errtext_swi(n);
    CHECK(!memcmp(&cpu,&arm,sizeof arm) && !memcmp(cp,sysreg,sizeof cp) && io==io_count);
    return hits;
}

static void output_tests(void)
{
    uint8_t *base=(uint8_t *)main_ram+MIB;
    uint8_t *text=base+0x800;
    reset_match();
    for (unsigned n=0;n<0x50000;n++)
        CHECK(rpc_errtext_call(n)==(n<3 || n==43 || n==70 || (n>=256 && n<512)));
    static const char a[]="The area of memory reserved for reloc";
    static const char b[]="atable modules IS FULL.";
    memcpy(text,a,sizeof a);
    CHECK(!observe(2,TEXT,0)); // OS_Write0, omit terminating NUL
    updatemode(19); // Nested WrchV output must not disturb the outer prefix
    CHECK(!observe(0,'Q',0));
    updatemode(16);
    memcpy(text,b,sizeof b);
    CHECK(!observe(0x46,TEXT,sizeof b-3));
    CHECK(observe(0,'l',0)==RPC_TEXT_RMA);
    memcpy(text,"Postmor",8);
    current=TEXT-4;
    CHECK(!observe(1,0xdeadbeef,0)); // OS_WriteS uses PC+4
    unsigned hits=0;
    for (const char *s="tem  reque\r\nsted";*s;s++) hits|=observe(0x100+*s,0,0);
    CHECK(hits==RPC_TEXT_POSTMORTEM);
    static const char stack[]="Unknown\0in function set_mode\r\nreserved for fonts is full";
    memcpy(text,stack,sizeof stack);
    CHECK(observe(0x46,TEXT,sizeof stack)==(RPC_TEXT_MODE|RPC_TEXT_FONT));
    CHECK(!observe(0x46,TEXT,sizeof stack) && !memcmp(text,stack,sizeof stack));
    for (unsigned i=0;i<3;i++) {
        main_ram[(MIB+0x800)/4]=1+256*i;
        unsigned expected[]={0,RPC_GENERATE_RMA,RPC_GENERATE_FONT};
        CHECK(observe(43,TEXT,0)==expected[i]);
        CHECK(!observe(43,TEXT,0));
    }
    CHECK(rpc_text_reported==63);

    reset_match();
    memset(text,' ',RPC_TEXT_LIMIT);
    memcpy(text+RPC_TEXT_LIMIT,stack,sizeof stack);
    CHECK(!observe(0x46,TEXT,UINT32_MAX));
    CHECK(!observe(0x46,TEXT,0));
    CHECK(!observe(2,TEXT,0));
    current=UINT32_MAX-3;
    CHECK(!observe(1,0,0));
    // The following MiB is unmapped. Reject cross-boundary reads, I/O,
    // a user access to an SVC-only page, and a partial error number.
    main_ram[(PAGE>>20)+2]=0x03200c02;
    main_ram[(PAGE>>20)+3]=(RAM+MIB)|0x402;
    sysreg[5]=0xbeef; sysreg[6]=0xcafefeed;
    memcpy(base+MIB-7,"postmor",7);
    CHECK(!observe(2,PAGE+MIB-7,0));
    CHECK(!observe(43,PAGE+MIB-2,0));
    memcpy(text,"tem requested",14);
    CHECK(!observe(2,TEXT,0));
    memcpy(text,stack,sizeof stack);
    CHECK(!observe(2,PAGE+2*MIB,0) && !observe(43,PAGE+2*MIB,0));
    CHECK(!observe(0x46,TEXT+3*MIB,sizeof stack));
    CHECK(!observe(0x46,UINT32_MAX,UINT32_MAX));
    memcpy(text,"postmor",8);
    CHECK(!observe(2,TEXT,0));
    rpc_batch.completed+=9000000;
    memcpy(text,"tem requested",14);
    CHECK(!observe(2,TEXT,0) && !rpc_text_reported);
}

static void live_call(unsigned mode)
{
    ARMState oracle;
    for (unsigned pass=0;pass<3;pass++) {
        reset_match();
        arm_reset(CPUModel_SA110);
        updatemode(mode);
        arm.reg[0]=TEXT; arm.reg[1]=20;
        arm.reg[15]=(ENTRY+8)|(mode ? 0 : 0x0c000000);
        arm.reg[16]=0xc0|mode;
        swi_entries=32; rpc_batch.trace=0;
        rpc_batch.reference=pass==0;
        rpc_trace70=pass!=1;
        wimp_init=pass!=0;
        unsigned long long before=steps;
        CHECK(arm_exec()==200 && steps-before==200 && swi_entries==82);
        CHECK(rpc_text_reported==(pass==2 ? RPC_TEXT_POSTMORTEM : 0));
        if (!pass) memcpy(&oracle,&arm,sizeof arm);
        else CHECK(!memcmp(&oracle,&arm,sizeof arm));
    }
}

int main(void)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    CHECK(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=1; arm_reset(CPUModel_SA110);
    main_ram[0]=main_ram[ENTRY>>20]=0xc02;
    main_ram[PAGE>>20]=(RAM+MIB)|0xc02;
    rpc_rom_base=image; rpc_rom_bytes=ROM_WINDOW;
    cp_count=32;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    updatemode(16);
    output_tests();
    image[2]=0xe1b0f00e; // MOVS pc,lr
    const uint32_t loop[]={0xe2822001,0xef020046,0xeafffffc}; // ADD, XOS_WriteN, B
    memcpy(image+(ENTRY%MIB)/4,loop,sizeof loop);
    memcpy((uint8_t *)main_ram+MIB+0x800,"Postmortem requested",20);
    live_call(0);
    live_call(16);
    puts("PASS: bounded CLI diagnostics, split output, MMU denial, live 26/32 XOS_WriteN and trace gates");
    free(video); free(main_ram); free(image);
    return 0;
}
