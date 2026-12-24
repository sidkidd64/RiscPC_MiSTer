// SPDX-License-Identifier: GPL-2.0-only
// Differential stream load test. One source competes with the next
// read for the same grant, but every read must observe the live word.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(c) do { if (!(c)) fatal("Load72 line %d: %s\n",__LINE__,#c); } while (0)
enum { A=0x02108000, B=A^0x41000, CODE=A-1024, L2=RAM+0x8000,
       SMALL=0x01800000, GAP=0x01000000, SLICES=96 };
static unsigned hits, guards[2], empty[2];
static struct state72 {
    ARMState cpu;
    unsigned pc,op,priv;
} oracle[SLICES];

static void setup(unsigned mode,unsigned path)
{
    rpc_stream_mode(0);
    REQUIRE(!rpc_stream_load);
    REQUIRE(!setenv("RISCPC_STREAM_LOAD",path==1 ? "0":"1",1));
    rpc_stream_mode(1);
    REQUIRE(rpc_stream_load==(path!=1));
    rpc_batch.reference=!path;
    arm_reset(CPUModel_SA110); updatemode(mode);
    for (unsigned r=0;r<15;r++) arm.reg[r]=0;
    arm.reg[15]=(CODE+8)|(mode&16 ? 0 : (0x0c000000|mode));
    arm.reg[16]=0xc0|mode;
    bank_a.mask=bank_a.status=bank_b.mask=bank_f.mask=0;
    sync_lines();
    main_ram[A>>20]=(RAM+MIB)|0xc02;
    cp15_write(0xee080f17,0);
}

static void trial(unsigned mode,uint32_t op)
{
    const uint32_t body[]={
        op,            // LDR / LDRBNE / LDRSH at prefix zero
        0xe0244002,    // EOR r4,r4,r2
        0xe0a55008,    // ADC r5,r5,r8 (carry and writeback)
        0xe1a0800a,    // MOV r8,r10
        0xe5996000,    // LDR r6,[r9] (competing grant)
        0xe0277006,    // EOR r7,r7,r6
        0xe2800001,    // ADD r0,r0,#1
        0xe3100001,    // TST r0,#1
        0xe05bb002,    // SUBS r11,r11,r2
        0xeafffff5     // B loop
    };
    for (unsigned path=0;path<3;path++) {
        setup(mode,path);
        arm.reg[9]=B;
        for (unsigned p=1;p<=2;p++)
            memcpy(main_ram+(p*MIB+(CODE%MIB))/4,body,sizeof body);
        unsigned g=rpc_batch.guards, z=rpc_batch.empty_guards, h=rpc_stream_hits, irq=irq_entries;
        for (unsigned i=0;i<SLICES;i++) {
            // Guest table writes and host CP15 flushes. Change backing
            // under the same VA and edit the contents between slices.
            if (!(i%24)) {
                unsigned desc=(RAM+MIB*(1+(i/24)%2))|0xc02;
                if (i%48) rpc_write32(RAM+4*(A>>20),desc);
                else { main_ram[A>>20]=desc; cp15_write(0xee080f17,0); }
            }
            unsigned offset=(i&8 ? 1016 : 32)+(i&7);
            arm.reg[8]=arm.reg[10]=A+offset;
            arm.reg[3]=i&3;
            for (unsigned j=0;j<3;j++)
                rpc_write32(A+(offset&~3u)+4*j,0xab0348c1u*(i+3*j+1));
            rpc_write32(A+4,0xf012a054u*i);
            rpc_write32(B,i*0x2030405u+1);
            bank_a.status=bank_a.mask=(i&4) ? 0x20 : 0;
            sync_lines();
            unsigned long long t=steps;
            REQUIRE(arm_exec()==200 && steps==t+200 && irq_entries==irq);
            REQUIRE(arm.mode==mode && PC==CODE && current==CODE+36 && last_op==body[9]);
            REQUIRE(arm.reg[0]==20*(i+1) && arm.reg[8]==A+offset && arm.event==!!bank_a.mask);
            struct state72 now={.pc=current,.op=last_op,.priv=memmode};
            memcpy(&now.cpu,&arm,sizeof arm);
            if (!path) oracle[i]=now;
            else if (memcmp(oracle+i,&now,sizeof now))
                fatal("Load mismatch mode=%x path=%u op=%08x slice=%u\n",mode,path,op,i);
        }
        if (path<2) REQUIRE(h==rpc_stream_hits);
        if (path) {
            guards[path-1]+=rpc_batch.guards-g;
            empty[path-1]+=rpc_batch.empty_guards-z;
            hits+=rpc_stream_hits-h;
        }
    }
}

static void permissions(void)
{
    setup(16|SUPERVISOR,2);
    main_ram[SMALL>>20]=L2|1;
    main_ram[(L2-RAM)/4]=(RAM+3*MIB)|0xff2;
    cp15_write(0xee080f17,0);
    for (unsigned b=0;b<2;b++) {
        mem_set_privilege(b);
        REQUIRE(!rpc_stream_read_page(rpc_tag(SMALL)^1));
        REQUIRE(rpc_stream_read_page(rpc_tag(SMALL))==main_ram+3*MIB/4);
        REQUIRE(rpc_stream_read_page(rpc_tag(SMALL+1024))==main_ram+3*MIB/4+256);
    }
    REQUIRE(table_used[backing_page(L2)]);
    // AP=1 at the first 1 KiB only. An invalid privilege, MMIO or a
    // gap MUST stay in the decoder. No speculative FAR/FSR updates.
    rpc_write8(L2,0xd2);
    uint32_t fsr=sysreg[5],far=sysreg[6];
    mem_set_privilege(0);
    REQUIRE(!rpc_stream_read_page(rpc_tag(SMALL)));
    REQUIRE(!rpc_scalar(SMALL,1));
    REQUIRE(!rpc_stream_read_page(rpc_tag(GAP)));
    REQUIRE(!rpc_stream_read_page(rpc_tag(0x03200000)));
    REQUIRE(!rpc_stream_read_page(rpc_tag(0x06000000)));
    REQUIRE(fsr==sysreg[5] && far==sysreg[6] && !rpc_abort.pending);
    REQUIRE(rpc_stream_read_page(rpc_tag(SMALL+1024))==main_ram+3*MIB/4+256);
    mem_set_privilege(1);
    REQUIRE(rpc_stream_read_page(rpc_tag(SMALL))==main_ram+3*MIB/4);
    rpc_write32(L2,(RAM+4*MIB)|0xff2);
    REQUIRE(rpc_stream_read_page(rpc_tag(SMALL))==main_ram+4*MIB/4);
    main_ram[(L2-RAM)/4]=0;
    cp15_write(0xee080f17,0);
    REQUIRE(!rpc_stream_read_page(rpc_tag(SMALL)));
    rpc_stream_mode(0);
    REQUIRE(!rpc_stream_read_page(rpc_tag(A)));
}

static void fallback(void)
{
    setup(16|SUPERVISOR,2);
    const uint32_t body[]={0xe4982004,0xe1a0800a,0xe2800001,0xeafffffb};
    memcpy(main_ram+(MIB+CODE%MIB)/4,body,sizeof body);
    arm.reg[10]=arm.reg[8]=GAP;
    unsigned h=rpc_stream_hits;
    unsigned long long old=gap_reads;
    for (unsigned i=0;i<32;i++) {
        REQUIRE(arm_exec()==200 && PC==CODE && current==CODE+12);
        REQUIRE(arm.reg[8]==GAP && arm.reg[0]==50*(i+1) && !arm.reg[2]);
    }
    REQUIRE(gap_reads==old+1600 && h==rpc_stream_hits);
}

// Enter an already translated first-op LDRSH after its source lost
// permission. The scalar abort must use the upper halfword's original
// unaligned address, not the page VA supplied to the cold stub.
static void hot_abort(unsigned mode)
{
    setup(mode,2);
    const uint32_t body[]={0xe19820f3,0xe2800001,0xeafffffe,0xeafffffb};
    const uint32_t vector[]={
        0xee15af10, // MRC p15,0,r10,c5,c0,0
        0xee16bf10, // MRC p15,0,r11,c6,c0,0
        0xe1a0100e, // MOV r1,lr
        0xe25ef004  // SUBS pc,lr,#4
    };
    main_ram[0]=(RAM+5*MIB)|0xc02;
    memcpy(main_ram+(5*MIB+16)/4,vector,sizeof vector);
    memcpy(main_ram+(MIB+CODE%MIB)/4,body,sizeof body);
    main_ram[(L2-RAM)/4]=(RAM+3*MIB)|0xff2;
    main_ram[3*MIB/4]=0x80108126;
    arm.reg[8]=SMALL;
    arm.reg[3]=3;
    // The branch fetches CODE's quarter before entering the hot load.
    unsigned h=rpc_stream_hits;
    for (unsigned i=0;i<48;i++) {
        cp15_write(0xee080f17,0);
        arm.reg[15]=(CODE+12+8)|(mode&16 ? 0 : (0x0c000000|mode));
        REQUIRE(arm_exec()==200 && PC==CODE+8 && arm.reg[2]==0xffff8010);
    }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    REQUIRE(rpc_stream_hits>h);
#endif
    h=rpc_stream_hits;
    unsigned delivered=rpc_abort.deliveries;
    rpc_write32(L2,0);
    arm.reg[15]=(CODE+12+8)|(mode&16 ? 0 : (0x0c000000|mode));
    arm.reg[2]=0x1234abcd;
    REQUIRE(arm_exec()==200 && PC==CODE+8 && !arm.event && arm.mode==mode);
    REQUIRE(rpc_abort.deliveries==delivered+1 && h==rpc_stream_hits);
    REQUIRE(arm.reg[0]==49 && arm.reg[1]==CODE+8 && arm.reg[2]==0x1234abcd);
    REQUIRE(arm.reg[10]==7 && arm.reg[11]==SMALL+3);
}

int main(void)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    REQUIRE(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=watch_ram=1;
    arm_reset(CPUModel_SA110); cp_count=32; rpc_batch.trace=0;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    main_ram[RAM>>20]=RAM|0xc02;
    main_ram[GAP>>20]=GAP|0xc02;
    main_ram[0x32]=0x03200c02;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    REQUIRE(rpc_entry(A,1)==rpc_entry(B,1));
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    const uint32_t ops[]={0xe5982001,0x14d82001,0xe19820f3,0xe5b82004,0xe59f23fc};
    for (unsigned i=0;i<4;i++)
        for (unsigned j=0;j<5;j++) trial(modes[i],ops[j]);
    permissions();
    fallback();
    for (unsigned i=0;i<4;i++) hot_abort(modes[i]);
    printf("Stream load rescued=%u guards=%u->%u empty_guard=%u->%u\n",
           hits,guards[0],guards[1],empty[0],empty[1]);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    REQUIRE(hits>10000 && guards[1]*2<guards[0] && empty[1]*2<empty[0]);
#endif
    puts("PASS: 1920 stream load slices each scalar, control and native, remaps, AP, IRQ, gaps");
    free(image);free(main_ram);free(video);
    return 0;
}
