// SPDX-License-Identifier: GPL-2.0-only
// Unmap an SA-110 halfword source. Only guest code at the data-abort
// vector may repair the translation and retry, or choose to skip it.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(c) do { if (!(c)) fatal("Abort test line %d: %s\n",__LINE__,#c); } while (0)
enum {
    BASE=0x00200100, LOAD=BASE+199*4, SRC=0x00840a30,
    L2=RAM+0x1a000, SLOT=L2+((SRC>>10)&0x3fc), DATA=RAM+3*MIB,
    VALID=DATA|0xff2, PSR=0xa00000c0
};

static void prepare(unsigned mode,unsigned variant,unsigned repair,unsigned held)
{
    arm_reset(CPUModel_SA110);
    rpc_reset_translations(); // test setup rewrites the code and vector in-place
    updatemode(mode);
    invalidate_mappings();
    rpc_batch.trace=0;
    uint32_t *p=main_ram+BASE/4;
    for (unsigned i=0;i<199;i++) p[i]=0xe2800001; // ADD r0,r0,#1
    static const uint32_t loads[]={
        0xe19370f7, // LDRSH r7,[r3,r7]
        0xe11370f7, // LDRSH r7,[r3,-r7]
        0xe1d373b0, // LDRH r7,[r3,#48]
        0xe15373f0  // LDRSH r7,[r3,#-48]
    };
    p[199]=loads[variant];
    p[200]=0xe2844001; // ADD r4,r4,#1
    p[201]=0xeafffffe; // B .
    uint32_t *v=main_ram+(MIB+16)/4;
    v[0]=0xee15af10; // MRC p15,0,r10,c5,c0,0
    v[1]=0xee16bf10; // MRC p15,0,r11,c6,c0,0
    v[2]=0xe14fc000; // MRS r12,SPSR
    v[3]=0xe1a0100e; // MOV r1,lr
    v[4]=0xe1a02007; // MOV r2,r7
    v[5]=repair ? 0xe5856000 : 0xe1a00000; // STR r6,[r5] or NOP
    v[6]=repair ? 0xe25ef008 : 0xe25ef004; // SUBS pc,lr,#8 or #4
    main_ram[(SLOT-RAM)/4]=0;
    main_ram[(DATA-RAM+(SRC&4095))/4]=0x8001fedcu;
    arm.reg[15]=(BASE+8)|(mode&16 ? 0 : (0xac000000|mode));
    arm.reg[16]=PSR|mode;
    arm.reg[3]=(SRC+(held<<1))+((variant&1) ? 48 : -48);
    arm.reg[5]=SLOT; arm.reg[6]=VALID; arm.reg[7]=48;
    arm.reg[13]=0xbeef; arm.reg[14]=0xcafe;
    arm.abort_reg[0]=0x1234;
    bank_a.mask=bank_a.status=held ? 0x20 : 0;
    bank_b.mask=bank_f.mask=0;
    sync_lines();
}

static void trial(unsigned mode,unsigned variant,unsigned repair,unsigned held)
{
    prepare(mode,variant,repair,held);
    unsigned delivered=rpc_abort.deliveries, irqs=irq_entries;
    uint32_t addr=SRC+(held<<1);
    unsigned long long before=steps;
    REQUIRE(arm_exec()==200 && steps==before+200);
    REQUIRE(PC==0x10 && current==LOAD && arm.mode==(16|ABORT));
    REQUIRE(!rpc_abort.pending && rpc_abort.deliveries==delivered+1);
    REQUIRE(arm.reg[0]==199 && arm.reg[4]==0 && arm.reg[7]==48);
    REQUIRE(arm.reg[13]==0x1234 && arm.reg[14]==LOAD+8);
    REQUIRE(arm.spsr[ABORT]==(PSR|mode));
    REQUIRE(sysreg[5]==7 && sysreg[6]==addr && arm.event==held);
    REQUIRE(physical(addr,PEEK)==UINT32_MAX && !rpc_scalar(addr,1));
    REQUIRE(!main_ram[(SLOT-RAM)/4]);
    REQUIRE(arm_exec()==200 && steps==before+400 && PC==LOAD+8);
    REQUIRE(arm.reg[10]==7 && arm.reg[11]==addr && arm.reg[12]==(PSR|mode));
    REQUIRE(arm.reg[1]==LOAD+8 && arm.reg[2]==48);
    REQUIRE(arm.reg[13]==0xbeef && arm.reg[14]==0xcafe && arm.mode==mode);
    REQUIRE(arm.reg[4]==1 && arm.event==held && irq_entries==irqs);
    REQUIRE(memmode==!!ARM_MODE_PRIV(mode) && !rpc_abort.pending);
    REQUIRE(rpc_abort.deliveries==delivered+1);
    uint32_t expected=held ? 0x8001 : 0xfedc;
    if (variant!=2) expected|=0xffff0000;
    REQUIRE(arm.reg[7]==(repair ? expected : 48));
    REQUIRE(main_ram[(SLOT-RAM)/4]==(repair ? VALID : 0));
}

// Warm a native block with a valid translation, then fault inside it.
// The guest must see the precise address, leave Rd untouched on entry,
// repair the descriptor and successfully retry once.
static void hot_trial(unsigned reference)
{
    rpc_batch.reference=reference;
    prepare(16|SUPERVISOR,0,1,0);
    main_ram[(SLOT-RAM)/4]=VALID;
    for (unsigned i=0;i<32;i++) {
        arm.reg[15]=LOAD-24+8;
        arm.reg[7]=48;
        REQUIRE(arm_exec()==200 && PC==LOAD+8 && arm.reg[7]==0xfffffedc);
    }
    unsigned delivered=rpc_abort.deliveries;
    rpc_write32(SLOT,0);
    REQUIRE(!rpc_scalar(SRC,1) && physical(SRC,PEEK)==UINT32_MAX);
    arm.reg[15]=LOAD-24+8;
    arm.reg[7]=48;
    arm.reg[0]=arm.reg[4]=0;
    REQUIRE(arm_exec()==200 && PC==LOAD+8 && !arm.event);
    REQUIRE(rpc_abort.deliveries==delivered+1 && !rpc_abort.pending);
    REQUIRE(arm.reg[0]==6 && arm.reg[4]==1 && arm.reg[7]==0xfffffedc);
    REQUIRE(arm.reg[1]==LOAD+8 && arm.reg[2]==48);
    REQUIRE(arm.reg[10]==7 && arm.reg[11]==SRC);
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
    main_ram[BASE>>20]=(RAM+2*MIB)|0xc02;
    main_ram[SRC>>20]=L2|0x11;
    main_ram[RAM>>20]=RAM|0x402;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    if (argc==2) {
        prepare(19,0,0,0);
        uint32_t *v=main_ram+(MIB+16)/4;
        if (!strcmp(argv[1],"--nested")) *v=0xe19370f7;
        else if (!strcmp(argv[1],"--loop")) *v=0xe25ef008;
        else if (!strcmp(argv[1],"--other")) main_ram[LOAD/4]=0xe5937000;
        else return 2;
        for (int i=0;i<3;i++) arm_exec();
        return 1; // strict cases must stop with exit status 3
    }
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    for (unsigned stream=0;stream<2;stream++) {
        rpc_stream_mode(stream);
        for (int reference=1;reference>=0;--reference) {
            rpc_batch.reference=reference;
            for (unsigned i=0;i<4;i++)
                for (unsigned variant=0;variant<4;variant++)
                    for (unsigned repair=0;repair<2;repair++)
                        for (unsigned held=0;held<2;held++)
                            trial(modes[i],variant,repair,held);
            hot_trial(reference);
        }
    }
    REQUIRE(rpc_abort.deliveries==260);
    puts("PASS: 260 data aborts, LDRSH/LDRH, 26/32, live vector repair/retry, skip, held IRQ");
    free(image);free(main_ram);free(video);
    return 0;
}
