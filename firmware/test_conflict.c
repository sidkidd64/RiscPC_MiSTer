// SPDX-License-Identifier: GPL-2.0-only
// Run the same guest on v64, v65 and v66. Two data pages share a
// primary tag row. Exercise every slice boundary in the 19-word loop.
#define main firmware_main
#include "icebird.c"
#undef main
enum {
    TEXT=0x02100000, DATA=0x02800000, ALIAS=0x02900000, STACK=0x02c11000,
    TABLE=0x02400000, STRIDE=0x41000, LAP=19, WINDOWS=16*LAP
};
static struct conflict_state {
    ARMState cpu;
    uint32_t pc,op,priv,stack[2];
} oracle[WINDOWS];

static void prepare(unsigned mode,unsigned scalar)
{
    rpc_batch.reference=scalar;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    for (unsigned r=0;r<15;r++) arm.reg[r]=0;
    arm.reg[8]=DATA;
    arm.reg[9]=DATA+STRIDE;
    arm.reg[10]=DATA+1024;
    arm.reg[13]=STACK;
    arm.reg[15]=(TEXT+8)|(mode&16 ? 0 : (0x0c000000|mode));
    arm.reg[16]=0xc0|mode;
    bank_a.status=bank_a.mask=bank_b.mask=bank_f.mask=0;
    sync_lines();
    main_ram[DATA>>20]=(RAM+2*MIB)|0xc02;
    cp15_write(0xee080f17,0);
    for (unsigned b=2;b<4;b++) {
        uint32_t *p=main_ram+b*MIB/4;
        for (unsigned i=0;i<64;i++) {
            for (unsigned j=0;j<3;j++)
                p[j*STRIDE/4+i]=0x12345679u*(b*1000+j*101+i);
            p[256+i]=0x76543211u*(b*100+i);
        }
    }
    rpc_write32(STACK,0);
    rpc_write32(STACK+4,0);
}

// One epoch is 19 full slices, exactly 200 guest iterations. The next
// PC is back at TEXT and both row pointers are live in the ARM state.
static void swap_rows(void)
{
    uint32_t first=arm.reg[8];
    arm.reg[8]=arm.reg[9];
    arm.reg[9]=first;
}

static void trial(unsigned mode)
{
    unsigned privileged=(mode&15)!=0;
    for (unsigned fast=0;fast<2;fast++) {
        prepare(mode,!fast);
        unsigned irqs=irq_entries,native=rpc_batch.translated;
        for (unsigned i=0;i<WINDOWS;i++) {
            // Alternately update a live first-level descriptor by a guest
            // store and by an explicit host edit followed by a TLB flush.
            // User runs get AP=2, privileged runs AP=1. The alias remains
            // writable so the payload can change under a warm translation.
            unsigned b=2+(i/(4*LAP))%2;
            if (!(i%(4*LAP))) {
                unsigned desc=(RAM+b*MIB)|(privileged ? 0x402 : 0x802);
                if (b==2) {
                    main_ram[DATA>>20]=desc;
                    cp15_write(0xee080f17,0);
                } else rpc_write32(TABLE+4*(DATA>>20),desc);
                mem_set_privilege(0);
                if (physical(DATA,PEEK)!=(privileged ? UINT32_MAX : RAM+b*MIB))
                    fatal("Conflict permissions mode=%x i=%u\n",mode,i);
                mem_set_privilege(privileged);
            }
            if (!(i%LAP)) {
                unsigned row=1+(i/(2*LAP))%2;
                arm.reg[8]=DATA;
                arm.reg[9]=DATA+row*STRIDE;
                if ((i/LAP)&1) swap_rows();
                bank_a.mask=bank_a.status=(i/LAP)%3==1 ? 0x20 : 0;
                sync_lines();
            }
            unsigned alias=ALIAS+(b-2)*MIB;
            rpc_write32(alias+(arm.reg[8]-DATA)+4*(i&63),0xb1714321u*i);
            rpc_write32(alias+(arm.reg[9]-DATA)+4*(i&32),0x6acd4321u*(i+1));
            unsigned long long before=steps;
            unsigned n=(i+1)*200;
            if (arm_exec()!=200 || steps-before!=200 || irq_entries!=irqs ||
                arm.event!=!!bank_a.mask || arm.mode!=mode || PC!=TEXT+4*(n%LAP) ||
                current!=TEXT+4*((n-1)%LAP))
                fatal("Conflict boundary mode=%x fast=%u i=%u pc=%08x\n",mode,fast,i,PC);
            struct conflict_state now;
            memset(&now,0,sizeof now);
            memcpy(&now.cpu,&arm,sizeof arm);
            now.pc=current; now.op=last_op; now.priv=memmode;
            memcpy(now.stack,main_ram+(4*MIB+STACK%MIB)/4,sizeof now.stack);
            if (!fast) memcpy(oracle+i,&now,sizeof now);
            else if (memcmp(oracle+i,&now,sizeof now))
                fatal("Conflict mismatch mode=%x i=%u pc=%08x op=%08x\n",mode,i,current,last_op);
        }
        if (arm.reg[0]!=3200 || (!fast && rpc_batch.translated!=native))
            fatal("Conflict lap count or scalar coverage\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        if (fast && rpc_batch.translated-native<WINDOWS*100)
            fatal("Missing native conflict loop mode=%x\n",mode);
#endif
    }
}
int main(int argc,char **argv)
{
    image=calloc(1,ROM_WINDOW);
    main_ram=calloc(1,128*MIB);
    video=calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=watch_ram=1;
    arm_reset(CPUModel_SA110);
    cp_count=32; rpc_batch.trace=0;
    main_ram[TEXT>>20]=(RAM+MIB)|0xc02;
    main_ram[TABLE>>20]=RAM|0xc02;
    main_ram[ALIAS>>20]=(RAM+2*MIB)|0xc02;
    main_ram[(ALIAS>>20)+1]=(RAM+3*MIB)|0xc02;
    main_ram[STACK>>20]=(RAM+4*MIB)|0xc02;
    // Touch the second colliding page once every 32 laps. Ordinary
    // table loads, a byte lookup, a literal and stack accesses dominate.
    const uint32_t loop[LAP]={
        0xe2800001,0xe200103f, // ADD r0,r0,#1 and AND r1,r0,#63
        0xe7982101,0xe0933002, // LDR r2,[r8,r1,LSL #2] and ADDS
        0xe58d3004,0xe7da4001, // STR r3,[sp,#4] and LDRB r4,[r10,r1]
        0xe0a55004,0xe310001f, // ADC and TST r0,#31
        0xe1a06008,0x01a06009, // MOV r6,r8 and MOVEQ r6,r9
        0xe7966101,0xe0255006, // LDR r6,[r6,r1,LSL #2] and EOR
        0xe59f70c8,0xe08773e5, // LDR r7,[pc,#200] and ADD r7,r7,r5,ROR #7
        0xe59db004,0xe02bb007, // LDR r11,[sp,#4] and EOR
        0xe08ee00b,0xe58de000, // ADD r14,r14,r11 and STR r14,[sp]
        0xeaffffec             // B loop
    };
    memcpy(main_ram+MIB/4,loop,sizeof loop);
    main_ram[MIB/4+64]=0x3a6c76b2;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    if (rpc_entry(DATA,1)!=rpc_entry(DATA+STRIDE,1) ||
        rpc_entry(DATA,1)!=rpc_entry(DATA+2*STRIDE,1) ||
        rpc_entry(DATA,1)==rpc_entry(STACK,1)) fatal("Conflict test layout\n");
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    for (unsigned i=0;i<4;i++) trial(modes[i]);
    puts("PASS: 1216 paired conflict windows, MMU aliases, remaps, permissions and held IRQ");
    if (argc==2 && !strcmp(argv[1],"--bench")) {
        enum { COUNT=4560000 };
        prepare(SUPERVISOR,0);
        for (unsigned i=0;i<LAP;i++) arm_exec(); // warm 200 laps
        unsigned native=rpc_batch.translated;
        unsigned long long before=steps,start=rpc_now();
        // Each colliding page is the hot source for half the test.
        // Keep the same guest code and avoid artificial cache flushes.
        for (unsigned i=0;i<COUNT/(200*LAP);i++) {
            for (unsigned j=0;j<LAP;j++) arm_exec();
            swap_rows();
        }
        unsigned long long elapsed=rpc_now()-start;
        uint32_t digest=0;
        for (unsigned i=0;i<17;i++) digest=digest*31+arm.reg[i];
        if (digest!=0x14760529u || !elapsed || steps-before!=COUNT || arm.event || arm.mode!=SUPERVISOR ||
            PC!=TEXT || arm.reg[0]!=240200 || rpc_read32(STACK)!=arm.reg[14] ||
            rpc_read32(STACK+4)!=arm.reg[3])
            fatal("Conflict timing result mismatch digest=%08x\n",digest);
        printf("Synthetic conflict MIPS=%.2f native=%.1f%% steps=%u digest=%08x\n",
               2.0*COUNT/elapsed,100.0*(rpc_batch.translated-native)/COUNT,COUNT,digest);
    }
    free(image); free(main_ram); free(video);
    return 0;
}
