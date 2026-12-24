// SPDX-License-Identifier: GPL-2.0-only
// Two 1 KiB data pages sharing a write grant index. The timed loop
// writes one word every lap and one byte on three of every four laps.
// There is no guest code or page table on either timed destination.
#define main firmware_main
#include "icebird.c"
#undef main
enum {
    ST_PC=0x00119f38, ST_TABLE=0x00400000, ST_A=0x00800000, ST_STEP=0x41000,
    ST_B=ST_A+ST_STEP, ST_ALIAS=0x01800000, ST_VID=0x03800000,
    ST_WORDS=20, ST_SLICES=256
};
static const uint32_t store_loop[ST_WORDS]={
    0xe2800001,0xe20010ff, // ADD r0,r0,#1 and AND r1,r0,#255
    0xe0222380,0xe08335e2, // EOR r2,r2,r0,LSL #7 and ADD r3,r3,r2,ROR #11
    0xe0884101,0xe02553e3, // ADD r4,r8,r1,LSL #2 and EOR r5,r5,r3,ROR #7
    0xe5845000,            // STR r5,[r4]
    0xe0266283,0xe0877166, // EOR r6,r6,r3,LSL #5 and ADD r7,r7,r6,ROR #2
    0xe02aa182,0xe08cc003, // EOR r10,r10,r2,LSL #3 and ADD r12,r12,r3
    0xe026600c,0xe3100003, // EOR r6,r6,r12 and TST r0,#3
    0x17c96001,            // STRBNE r6,[r9,r1]
    0xe594e000,0xe08cc00e, // LDR r14,[r4] and ADD r12,r12,r14
    0xe0277006,0xe08aa005, // EOR r7,r7,r6 and ADD r10,r10,r5
    0xe0222007,0xeaffffeb  // EOR r2,r2,r7 and B loop
};

static struct store_state {
    ARMState cpu;
    uint32_t pc,op,priv,stores,last;
    uint32_t ram[4][256],vram[256];
} oracle[ST_SLICES];

static uint32_t *store_row(unsigned i)
{
    return main_ram+((2+i/2)*MIB+(i&1)*ST_STEP)/4;
}
static void store_start(unsigned mode,unsigned scalar)
{
    rpc_batch.reference=scalar;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    for (unsigned r=0;r<15;r++) arm.reg[r]=0;
    arm.reg[8]=ST_A; arm.reg[9]=ST_B;
    arm.reg[15]=(ST_PC+8)|(mode&16 ? 0 : (0x0c000000|mode));
    arm.reg[16]=0xc0|mode;
    bank_a.mask=bank_a.status=bank_b.mask=bank_f.mask=0;
    sync_lines();
    main_ram[ST_A>>20]=(RAM+2*MIB)|0xc02;
    cp15_write(0xee080f17,0);
    for (unsigned i=0;i<4;i++) memset(store_row(i),0,1024);
    memset(video+ST_STEP/4,0,1024);
    vram_writes=last_store_pc=0;
}

static void store_irq(unsigned i)
{
    bank_a.mask=bank_a.status=(i&31)<8 ? 0x20 : 0;
    sync_lines();
}

static void store_trial(unsigned mode)
{
    unsigned priv=(mode&15)!=0;
    for (unsigned fast=0;fast<2;fast++) {
        store_start(mode,!fast);
        unsigned irqs=irq_entries,native=rpc_batch.translated;
        for (unsigned i=0;i<ST_SLICES;i++) {
            // Alternate host TLB maintenance with tracked writes to L1.
            // Revoke USER access in the privileged trials. The other
            // aliases keep AP=3, even when they point to the same page.
            unsigned b=2+(i/64)%2;
            if (!(i&63)) {
                unsigned desc=(RAM+b*MIB)|(priv ? 0x402 : 0xc02);
                if (b==2) {
                    main_ram[ST_A>>20]=desc;
                    cp15_write(0xee080f17,0);
                } else rpc_write32(ST_TABLE+4*(ST_A>>20),desc);
                for (unsigned bank=0;bank<2;bank++) {
                    mem_set_privilege(bank);
                    if (rpc_scalar(ST_A,2) || rpc_scalar(ST_B,2) ||
                        physical(ST_A,PEEK)!=(!bank && priv ? UINT32_MAX : RAM+b*MIB))
                        fatal("Store permissions mode=%x bank=%u i=%u\n",mode,bank,i);
                }
                mem_set_privilege(priv);
            }
            if (!(i&15)) {
                // All pairs collide. Exercise unaligned word rotation,
                // overlapping byte aliases, and a tracked mirrored VRAM.
                unsigned alias=ST_ALIAS+(b-2)*16*MIB;
                switch ((i>>4)&3) {
                case 0: arm.reg[8]=ST_A;   arm.reg[9]=ST_B; break;
                case 1: arm.reg[8]=ST_A+3; arm.reg[9]=alias+ST_STEP+511; break;
                case 2: arm.reg[8]=ST_B+1; arm.reg[9]=alias+ST_STEP+128; break;
                case 3: arm.reg[8]=ST_A+2; arm.reg[9]=ST_VID+ST_STEP+768; break;
                }
                if (rpc_entry(arm.reg[8],2)!=rpc_entry(arm.reg[9],2))
                    fatal("Store collision layout i=%u\n",i);
            }
            if (!(i&7)) store_irq(i);
            unsigned long long before=steps;
            if (arm_exec()!=200 || steps-before!=200 || irq_entries!=irqs ||
                arm.event!=!!bank_a.mask || arm.mode!=mode || PC!=ST_PC ||
                current!=ST_PC+4*(ST_WORDS-1) || arm.reg[0]!=(i+1)*10)
                fatal("Store boundary mode=%x fast=%u i=%u pc=%08x\n",mode,fast,i,PC);
            struct store_state now;
            memset(&now,0,sizeof now);
            memcpy(&now.cpu,&arm,sizeof arm);
            now.pc=current; now.op=last_op; now.priv=memmode;
            now.stores=vram_writes; now.last=last_store_pc;
            for (unsigned j=0;j<4;j++) memcpy(now.ram[j],store_row(j),1024);
            memcpy(now.vram,video+ST_STEP/4,1024);
            if (!fast) memcpy(oracle+i,&now,sizeof now);
            else if (memcmp(oracle+i,&now,sizeof now))
                fatal("Store state mismatch mode=%x i=%u pc=%08x\n",mode,i,PC);
        }
        if (vram_writes!=480 || (!fast && rpc_batch.translated!=native))
            fatal("Store VRAM count or scalar coverage\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        if (fast && rpc_batch.translated-native<ST_SLICES*80)
            fatal("Store native coverage mode=%x\n",mode);
#endif
    }
}

int main(int argc,char **argv)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=watch_ram=1;
    arm_reset(CPUModel_SA110);
    cp_count=32; rpc_batch.trace=0;
    main_ram[ST_PC>>20]=(RAM+MIB)|0xc02;
    main_ram[ST_TABLE>>20]=RAM|0xc02;
    main_ram[ST_ALIAS>>20]=(RAM+2*MIB)|0xc02;
    main_ram[(ST_ALIAS>>20)+16]=(RAM+3*MIB)|0xc02;
    main_ram[ST_VID>>20]=(VRAM+2*MIB)|0xc02;
    memcpy(main_ram+ST_PC/4,store_loop,sizeof store_loop);
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
#if defined(RPC_STREAM67) && !defined(RPC_KEEP_DESKTOP)
    rpc_stream_mode(1);
#endif
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    for (unsigned i=0;i<4;i++) {
        if (i==2) {
            // Cover reconstructed grant index when writeback occupies r7.
            rpc_write32(ST_PC+6*4,0xe4845004);   // STR  r5,[r4],#4
            rpc_write32(ST_PC+14*4,0xe514e004); // LDR r14,[r4,#-4]
        }
        store_trial(modes[i]);
    }
    rpc_write32(ST_PC+6*4,store_loop[6]);
    rpc_write32(ST_PC+14*4,store_loop[14]);
    puts("PASS: 1024 paired store windows, STR and STRB, remaps, aliases and masked IRQ");
    if (argc==2 && !strcmp(argv[1],"--bench")) {
        enum { COUNT=4800000, WRITES=COUNT/ST_WORDS*7/4 };
        store_start(SUPERVISOR,0);
        for (unsigned i=0;i<20;i++) arm_exec(); // warm 200 laps
        unsigned native=rpc_batch.translated,irqs=irq_entries;
        unsigned guards=rpc_batch.guards,empty=rpc_batch.empty_guards;
        unsigned long long before=steps,start=rpc_now();
        for (unsigned i=0;i<COUNT/200;i++) {
            if (!(i&7)) store_irq(i);
            arm_exec();
        }
        unsigned long long elapsed=rpc_now()-start;
        uint32_t digest=0;
        for (unsigned i=0;i<15;i++) digest=digest*31+arm.reg[i];
        for (unsigned j=0;j<2;j++)
            for (unsigned i=0;i<256;i++) digest=digest*31+store_row(j)[i];
        if (digest!=0x3e6e4f61u || !elapsed || steps-before!=COUNT || irq_entries!=irqs ||
            arm.event || arm.mode!=SUPERVISOR || PC!=ST_PC ||
            arm.reg[0]!=240200 || vram_writes)
            fatal("Store timing result mismatch digest=%08x\n",digest);
        printf("Stores JIT guards=%u empty=%u writes=%u\n",
               rpc_batch.guards-guards,rpc_batch.empty_guards-empty,WRITES);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE) && defined(RPC_WRITE_WAY) && !defined(RPC_KEEP_DESKTOP)
        // After warm-up both RAM targets fit. Count exits independently
        // from elapsed time so a missing second way fails on any runner.
        if (rpc_batch.guards-guards>5000 || rpc_batch.translated-native<COUNT*9/10)
            fatal("Store native retry regression\n");
#endif
        printf("Synthetic stores MIPS=%.2f native=%.1f%% steps=%u digest=%08x\n",
               2.0*COUNT/elapsed,100.0*(rpc_batch.translated-native)/COUNT,COUNT,digest);
    }
    free(image); free(main_ram); free(video);
    return 0;
}
