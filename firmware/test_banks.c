// SPDX-License-Identifier: GPL-2.0-only
// Differential checks of shadow state, user aliases and the FPA exception
// protocol. The synthetic undefined handler returns without doing FPA maths.
#define main firmware_main
#include "icebird.c"
#undef main
#define CHECK(x) do { if (!(x)) fatal("Bank check failed line %d\n",__LINE__); } while (0)
struct sample {
    ARMState cpu;
    uint32_t *usr[16];
    uint32_t privilege, flags, cache, traps, pc, op;
};
static struct sample expected[484];
static void compare(unsigned i, int ref)
{
    struct sample now={.cpu=arm, .privilege=memmode, .flags=cpsr,
         .cache=pccache,.traps=fpa_traps,.pc=current,.op=last_op};
    // A live grant can bypass the scalar cache in either direction.
    // The two pages are the vector at 0 and the caller at 0x400.
    if (fpa_traps) {
        CHECK(pccache==UINT32_MAX || pccache==(PC>>10) ||
              (memmode && (pccache==0 || (pccache==1 && ARM_MODE_32(arm.mode)))));
        now.cache=PC>>10;
    }
    memcpy(now.usr,usrregs,sizeof now.usr);
    CHECK(i<484);
    if (ref) expected[i]=now;
    else if (memcmp(&now,expected+i,sizeof now)) {
        for (unsigned j=0;j<sizeof now;j++)
            if (((unsigned char *)&now)[j]!=((unsigned char *)(expected+i))[j])
                fprintf(stderr,"Mismatch %u at %u: %x vs %x\n",i,j,((unsigned char *)&now)[j],((unsigned char *)(expected+i))[j]);
        fatal("Bank mismatch at %u\n",i);
    }
}
static void transitions(int ref)
{
    static const unsigned modes[]={0,1,2,3,16,17,18,19,23,27,31};
    rpc_batch.reference=ref;
    arm_reset(CPUModel_SA110);
    unsigned n=sizeof modes/sizeof modes[0], k=0;
    for (unsigned r=0;r<4;r++) for (unsigned i=0;i<n;i++)
        for (unsigned j=0;j<n;j++) {
            updatemode(modes[i]);
            for (unsigned p=0;p<17;p++) arm.reg[p]=0x389bbb51u*(p+1+k);
            *usrregs[13]=0x88801234u+k;
            pccache=k;
            updatemode_at(modes[j],0x100);
            compare(k++,ref);
        }
}
static void traps(unsigned mode,int ref,unsigned count)
{
    rpc_batch.reference=ref;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    arm.reg[15]=0x408 | (mode&16 ? 0 : (0x6c000000 | mode));
    arm.reg[16]=0x600000c0 | mode;
    arm.reg[13]=0x11110000;
    arm.undef_reg[0]=RAM+0x1000;
    fpa_traps=fpa_pending=watch_fpa=0;
    rpc_batch.trace=0;
    for (unsigned i=0;i<64;i++) {
        CHECK(arm_exec()==200);
        compare(i,ref);
    }
    CHECK(arm.mode==mode && fpa_traps==count && arm.reg[0]==count && !watch_fpa);
    CHECK(arm.reg[13]==0x11110000 && arm.undef_reg[0]==RAM+0x1000);
}
static void status_loop(unsigned mode,int ref)
{
    rpc_batch.reference=ref;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    arm.reg[15]=0x408 | (mode&16 ? 0 : (0x6c000000 | mode));
    arm.reg[16]=0x600000c0 | mode;
    arm.reg[4]=0x8c000003;
    arm.spsr[SUPERVISOR]=0xa00000c0 | mode;
    fpa_traps=0;
    rpc_batch.trace=0;
    unsigned before=rpc_batch.accelerated;
    for (unsigned i=0;i<64;i++) {
        CHECK(arm_exec()==200);
        compare(i,ref);
    }
    if (!ref) CHECK(rpc_batch.accelerated-before>12000);
}
// With a seven-instruction loop a 200-step slice ends at every phase,
// including directly after the trap and immediately after its vector.
// Alternate the live literal and the stub in place without invalidation.
static void vectors(unsigned mode,int ref,int swi)
{
    rpc_batch.reference=ref;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    arm.reg[15]=0x408 | (mode&16 ? 0 : (0xac000000 | mode));
    arm.reg[16]=0xa00000c0 | mode;
    fpa_traps=swi_entries=12;
    fpa_pending=swi_pending=watch_fpa=watch_first_swi=rpc_batch.trace=0;
    image[256]=swi ? 0xef02001d : 0xee504110;
    image[257]=0xe2800001; // ADD r0,r0,#1
    image[258]=0xe1a02002; // MOV r2,r2
    image[259]=0xeafffffb; // B 0x400
    image[128]=0xe2811001; // ADD r1,r1,#1
    image[129]=image[131]=0xe1b0f00e; // MOVS pc,lr
    image[130]=0xe2811002; // ADD r1,r1,#2
    const unsigned slot=swi ? 2 : 1;
    const unsigned long long before=steps;
    for (unsigned i=0;i<63;i++) {
        image[slot]=(i&2) ? 0xe59ff390 : 0xe59ff39c;
        image[slot+2+0x390/4]=(i&1) ? 0x200 : 0x208;
        image[slot+2+0x39c/4]=(i&1) ? 0x208 : 0x200;
        CHECK(arm_exec()==200 && steps==before+200*(i+1));
        compare(i,ref);
    }
    CHECK(arm.mode==mode && PC==0x400 && arm.reg[0]==1800);
    CHECK((swi ? swi_entries : fpa_traps)==1812);
}
int main(void)
{
    image=calloc(1,ROM_WINDOW);
    main_ram=calloc(1,128*MIB);
    CHECK(image && main_ram);
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=1;
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    transitions(1); transitions(0);
    image[1]=0xe1b0f00e; // MOVS pc,lr
    image[256]=0xee504110; // RFS r4
    image[257]=0xe2800001; // ADD r0,r0,#1
    image[258]=0xeafffffc; // B 0x400
    unsigned modes[]={0,3,16,19};
    for (unsigned i=0;i<4;i++) { traps(modes[i],1,3200); traps(modes[i],0,3200); }
    image[1]=0xe92d4002; // STMDB sp!,{r1,lr}
    image[2]=0xe8fd8002; // LDMIA sp!,{r1,pc}^
    for (unsigned i=0;i<4;i++) { traps(modes[i],1,2560); traps(modes[i],0,2560); }
    // The guest uses a PC-relative LDR to follow the exception vector.
    // Reuse the same decoder cell with two live targets and an unaligned
    // literal. The vector itself executes in 32-bit undefined mode.
    image[128]=image[129]=0xe1b0f00e; // MOVS pc,lr
    for (unsigned j=0;j<2;j++) {
        image[1]=0xe59ff39c+j; // LDR pc,[pc,#0x39c] or #0x39d
        for (unsigned i=0;i<4;i++) {
            image[0x3a8/4]=j ? 0x00020400 : 0x200;
            traps(modes[i],1,2560);
            traps(modes[i],0,2560);
        }
    }
    for (unsigned i=0;i<4;i++) for (int swi=0;swi<=1;swi++) {
        vectors(modes[i],1,swi);
        vectors(modes[i],0,swi);
    }
    puts("PASS: 7200 FPA and 7200 SWI entries with changing vectors at all slice boundaries");
    // Alternate 26-bit IRQ and SVC banks. In 32-bit mode TEQP can
    // restore SPSR. The register and immediate encodings share no cell.
    image[256]=0xe10f1000; // MRS r1,CPSR
    image[257]=0xe14f2000; // MRS r2,SPSR
    image[258]=0xe33ff002; // TEQP pc,#2
    image[259]=0xe10f3000; // MRS r3,CPSR
    image[260]=0xe13ff004; // TEQP pc,r4
    image[261]=0xe10f5000; // MRS r5,CPSR
    image[262]=0xe59ff000; // LDR pc,[pc]
    for (unsigned i=0;i<4;i++) {
        image[264]=i<2 ? 0xa4000403 : 0x400; // keep the 26-bit PSR
        status_loop(modes[i],1);
        status_loop(modes[i],0);
    }
    puts("PASS: 484 bank transitions, 43520 FPA traps, LDR vectors and MRS/TEQP vs reference");
    free(main_ram);free(image);
}
