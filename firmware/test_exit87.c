// SPDX-License-Identifier: GPL-2.0-only
// A CP8 probe seen while the desktop was already restored. The only code
// that may choose the result or resume address is the guest's own handler.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(c) do { if (!(c)) fatal("CP8 test line %d: %s\n",__LINE__,#c); } while (0)
enum { SITE87=0x0221a0d4, START87=SITE87-199*4, PSR87=0x400000c0 };

static uint32_t *caller87, *vector87;
static void prepare87(unsigned mode,unsigned held,uint32_t op)
{
    arm_reset(CPUModel_SA110);
    rpc_reset_translations();
    invalidate_mappings();
    updatemode(mode);
    rpc_batch.trace=0;
    for (unsigned i=0;i<199;i++) caller87[i]=0xe2866001; // ADD r6,r6,#1
    caller87[199]=op;
    caller87[200]=0xe2844001; // ADD r4,r4,#1
    caller87[201]=0xeafffffe; // B .
    vector87[0]=0xe59ff014;   // LDR pc,[pc,#20], at 0x04
    vector87[7]=0x100;
    vector87[63]=0xe14f1000;  // MRS r1,SPSR
    vector87[64]=0xe1a0200e;  // MOV r2,lr
    vector87[65]=0xe1a03000;  // MOV r3,r0
    vector87[66]=0xe3a00073;  // MOV r0,#0x73
    vector87[67]=0xe1b0f00e;  // MOVS pc,lr
    arm.reg[15]=(START87+8)|(mode&16 ? 0 : (0x4c000000|mode));
    arm.reg[16]=PSR87|mode;
    arm.reg[0]=0xace0;
    arm.reg[13]=0xbeef; arm.reg[14]=0xcafe;
    arm.undef_reg[0]=0x1234;
    bank_a.mask=bank_a.status=held ? 0x20 : 0;
    bank_b.mask=bank_f.mask=0;
    sync_lines();
}

static void trial87(unsigned mode,unsigned held,unsigned kind)
{
    // AL, EQ (Z set) and NE (not executed).
    static const uint32_t op[]={0xee100810,0x0e105810,0x1e100810};
    prepare87(mode,held,op[kind]);
    unsigned irqs=irq_entries, count=rpc_cp8_87.deliveries;
    unsigned long long before=steps;
    REQUIRE(arm_exec()==200 && steps==before+200);
    REQUIRE(current==SITE87 && last_op==op[kind]);
    REQUIRE(arm.reg[0]==0xace0 && arm.reg[6]==199 && !arm.reg[4]);
    REQUIRE(arm.event==held && irq_entries==irqs);
    if (kind==2) {
        REQUIRE(PC==SITE87+4 && arm.mode==mode && rpc_cp8_87.deliveries==count);
    } else {
        REQUIRE(PC==4 && arm.mode==(16|UNDEFINED) && rpc_cp8_87.deliveries==count+1);
        REQUIRE(arm.reg[13]==0x1234 && arm.reg[14]==SITE87+4);
        REQUIRE(arm.spsr[UNDEFINED]==(PSR87|mode));
        REQUIRE(memmode && !fpa_pending && !rpc_abort.pending);
    }
    REQUIRE(arm_exec()==200 && steps==before+400 && PC==SITE87+8);
    REQUIRE(arm.mode==mode && arm.reg[13]==0xbeef && arm.reg[14]==0xcafe);
    REQUIRE(memmode==!!ARM_MODE_PRIV(mode) && arm.reg[4]==1);
    REQUIRE(arm.event==held && irq_entries==irqs && !fpa_traps);
    if (kind==2) REQUIRE(arm.reg[0]==0xace0 && !arm.reg[2]);
    else {
        REQUIRE(arm.reg[0]==0x73 && arm.reg[1]==(PSR87|mode));
        REQUIRE(arm.reg[2]==SITE87+4 && arm.reg[3]==0xace0);
    }
}

int main(int argc,char **argv)
{
    main_ram=calloc(1,128*MIB); image=calloc(1,ROM_WINDOW); video=calloc(1,2*MIB);
    REQUIRE(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=watch_ram=1;
    arm_reset(CPUModel_SA110);
    cp_count=32;
    main_ram[0]=(RAM+MIB)|0xc02;
    main_ram[START87>>20]=(RAM+2*MIB)|0xc02;
    caller87=main_ram+(2*MIB+(START87&(MIB-1)))/4;
    vector87=main_ram+(MIB+4)/4;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    if (argc==2) {
        prepare87(SUPERVISOR,0,0xee100810);
        if (!strcmp(argv[1],"--nested")) vector87[63]=0xee100810;
        else if (!strcmp(argv[1],"--loop")) vector87[63]=0xe25ef004;
        else if (!strcmp(argv[1],"--other")) caller87[199]=0xee100811;
        else if (!strcmp(argv[1],"--write")) caller87[199]=0xee000810;
        else return 2;
        for (int i=0;i<3;i++) arm_exec();
        return 1; // All negative cases should exit via stop() with status 3.
    }
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    for (int reference=1;reference>=0;--reference) {
        rpc_batch.reference=reference;
        for (unsigned i=0;i<4;i++)
            for (unsigned held=0;held<2;held++)
                for (unsigned kind=0;kind<3;kind++) trial87(modes[i],held,kind);
    }
    REQUIRE(rpc_cp8_87.deliveries==32);
    puts("PASS: CP8 guest undefined vector, 32 entries, 16 predicated skips, banks and held IRQ");
    free(image);free(main_ram);free(video);
    return 0;
}
