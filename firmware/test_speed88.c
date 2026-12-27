// SPDX-License-Identifier: GPL-2.0-only
// Distinct source pages collide in one two-way read set. Exercise a
// post-indexed byte load, rotated word load, condition codes, STRB and
// STM to mirrored VRAM. Compare both JIT policies with the scalar core.
#define main firmware_main
#include "icebird.c"
#undef main
#define CHECK88(x) do { if (!(x)) fatal("Speed88 line %d: %s\n",__LINE__,#x); } while (0)
enum { CODE88=0x00110000, A88=0x00800000, B88=A88^0x41000u, C88=A88^0x82000u,
       V88=0x02000000, MIRROR88=0x02600000, TEST88=0x01800000,
       L288=RAM+0x8000, N88=96 };
static const uint32_t loop88[]={
    0xe4d32001, // LDRB r2,[r3],#1
    0xe5945000, // LDR r5,[r4]
    0xe5967001, // LDR r7,[r6,#1]
    0xe0200002, // EOR r0,r0,r2
    0xe0b11005, // ADCS r1,r1,r5
    0xe4c81001, // STRB r1,[r8],#1
    0xe8890087, // STMIA r9,{r0-r2,r7}
    0xe28bb001, // ADD r11,r11,#1
    0xe1a0300c, // MOV r3,r12
    0xeafffff5  // B loop
};
static struct state88 {
    ARMState cpu;
    unsigned pc,op,priv,zeros,words,bytes,low,high,last;
    uint8_t changed[3],marks[3072/8],pixels[3072];
} gold88[N88];
static unsigned guards88[2],native88[2],reads88,stores88,lists88;

static void trial88(unsigned mode,unsigned path)
{
    rpc_reset_translations();
    rpc_fast88=path==2;
    rpc_batch.reference=!path;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    for (unsigned r=0;r<15;r++) arm.reg[r]=0;
    arm.reg[15]=(CODE88+8)|(mode&16 ? 0 : (0x0c000000|mode));
    arm.reg[16]=0xc0|mode;
    bank_a.mask=bank_a.status=bank_b.mask=bank_f.mask=0;
    sync_lines();
    memset(video,0xcc,3072);
    memset(vram_dirty,0,sizeof vram_dirty);
    memset(touched,0,sizeof touched);
    vram_writes=zero_stores=byte_stores=last_store_pc=0;
    pitch_trace.enabled=1; pitch_trace.low=2*MIB;
    pitch_trace.high=pitch_trace.words=pitch_trace.bytes=0;
    unsigned g=rpc_batch.guards,t=rpc_batch.translated,r=rpc_refill88;
    unsigned w=rpc_batch.native_vram,m=rpc_batch.native_stm;
    for (unsigned i=0;i<N88;i++) {
        if (!(i%24)) {
            unsigned desc=(RAM+MIB*(2+(i/24)%2))|0xc02;
            if (i%48) rpc_write32(RAM+4*(A88>>20),desc);
            else { main_ram[A88>>20]=desc; cp15_write(0xee080f17,0); }
        }
        // Keep three colliding data sources hot. Vary low bits and
        // deliberately cross a quarter with the STM on some slices.
        unsigned offset=i*83&1023;
        arm.reg[12]=arm.reg[3]=A88+offset;
        arm.reg[4]=B88+offset;
        arm.reg[6]=C88+offset;
        arm.reg[8]=(i&1 ? V88 : MIRROR88)+offset;
        arm.reg[9]=(i&1 ? MIRROR88 : V88)+(i%7 ? (1024+offset) : 1020);
        bank_a.mask=bank_a.status=(i&4) ? 0x20 : 0;
        sync_lines();
        unsigned long long before=steps;
        CHECK88(arm_exec()==200 && steps==before+200 && arm.event==!!bank_a.mask);
        CHECK88(PC==CODE88 && current==CODE88+36 && last_op==loop88[9]);
        CHECK88(arm.reg[11]==20*(i+1) && arm.reg[3]==A88+offset);
        struct state88 s;
        memset(&s,0,sizeof s);
        memcpy(&s.cpu,&arm,sizeof arm);
        s.pc=current; s.op=last_op; s.priv=memmode;
        s.zeros=zero_stores; s.last=last_store_pc;
        s.words=pitch_trace.words; s.bytes=pitch_trace.bytes;
        s.low=pitch_trace.low; s.high=pitch_trace.high;
        memcpy(s.changed,vram_dirty,sizeof s.changed);
        memcpy(s.marks,touched,sizeof s.marks);
        memcpy(s.pixels,video,sizeof s.pixels);
        if (!path) memcpy(gold88+i,&s,sizeof s);
        else if (memcmp(gold88+i,&s,sizeof s))
            fatal("Speed88 mismatch mode=%x path=%u slice=%u\n",mode,path,i);
    }
    if (path<2) CHECK88(r==rpc_refill88 && w==rpc_batch.native_vram && m==rpc_batch.native_stm);
    if (path) {
        guards88[path-1]+=rpc_batch.guards-g;
        native88[path-1]+=rpc_batch.translated-t;
        reads88+=rpc_refill88-r;
        stores88+=rpc_batch.native_vram-w;
        lists88+=rpc_batch.native_stm-m;
    }
}

static void denied88(void)
{
    rpc_batch.reference=0;
    main_ram[TEST88>>20]=L288|1;
    main_ram[(L288-RAM)/4]=(RAM+4*MIB)|0xfd2;
    cp15_write(0xee080f17,0);
    mem_set_privilege(0);
    uint32_t fsr=sysreg[5],far=sysreg[6],pa;
    CHECK88(!rpc_read_page88(rpc_tag(TEST88)));
    CHECK88(!rpc_read_page88(rpc_tag(TEST88+1024)^1));
    CHECK88(!rpc_read_page88(rpc_tag(0x03200000)));
    CHECK88(!rpc_read_page88(rpc_tag(0x01000000)));
    CHECK88(fsr==sysreg[5] && far==sysreg[6] && !rpc_abort.pending);
    CHECK88(rpc_read_page88(rpc_tag(TEST88+1024))==main_ram+MIB+256);
    mem_set_privilege(1);
    CHECK88(rpc_read_page88(rpc_tag(TEST88))==main_ram+MIB);
    CHECK88(table_used[backing_page(L288)]);
    CHECK88(!rpc_store_page88(V88,image,CODE88,0x8000));
    CHECK88(mapped_word(V88,2,&pa)==video);
    CHECK88(!rpc_store_page88(V88,video,CODE88,0x8000));
    CHECK88(!rpc_store_page88(V88,image,CODE88,0x801e));
    CHECK88(!rpc_store_page88(V88+1020,image,CODE88,3));
    table_used[backing_page(VRAM)]=1;
    CHECK88(!rpc_store_page88(V88,image,CODE88,0x8000));
    CHECK88(!rpc_store_page88(V88,image,CODE88,3));
    table_used[backing_page(VRAM)]=0;
    arm.reg[0]=0x1234abcd;
    CHECK88(rpc_store_page88(V88,image,CODE88,0x8000) && video[0]==arm.reg[0]);
    rpc_stream_mode(1);
    CHECK88(!rpc_read_page88(rpc_tag(TEST88)));
    CHECK88(!rpc_store_page88(V88,image,CODE88,0x8000));
}

int main(void)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    CHECK88(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=watch_ram=1;
    arm_reset(CPUModel_SA110); cp_count=32; rpc_batch.trace=0;
    main_ram[RAM>>20]=RAM|0xc02;
    main_ram[CODE88>>20]=(RAM+MIB)|0xc02;
    main_ram[V88>>20]=VRAM|0xc02;
    main_ram[MIRROR88>>20]=(VRAM+6*MIB)|0xc02;
    main_ram[0x32]=0x03200c02;
    main_ram[0x10]=0x01000c02;
    memcpy(main_ram+CODE88/4,loop88,sizeof loop88);
    for (unsigned j=2*MIB/4;j<4*MIB/4;j++) main_ram[j]=j*0x85e1f37bu;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    CHECK88(rpc_entry(A88,1)==rpc_entry(B88,1) && rpc_entry(A88,1)==rpc_entry(C88,1));
    const unsigned modes[]={USER,SUPERVISOR,16|USER,16|SUPERVISOR};
    for (unsigned i=0;i<4;i++) for (unsigned p=0;p<3;p++) trial88(modes[i],p);
    printf("Speed88 guards=%u->%u native=%u->%u read=%u str=%u stm=%u\n",
           guards88[0],guards88[1],native88[0],native88[1],reads88,stores88,lists88);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    CHECK88(reads88>1000 && stores88>1000 && lists88>1000);
    CHECK88(guards88[1]<guards88[0] && native88[1]>native88[0]);
#endif
    denied88();
    puts("PASS: Speed88 scalar/control/indexed, remaps, IRQ, denied grants, aliases and VRAM");
    free(image); free(main_ram); free(video);
    return 0;
}
