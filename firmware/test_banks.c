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
    // A native return can fetch through a grant while the scalar cache
    // still names the vector page or is invalid due to a privilege change.
    if (fpa_traps) {
        CHECK(pccache==UINT32_MAX || pccache==(PC>>10) || (pccache==0 && memmode));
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
    puts("PASS: 484 bank transitions and 23040 FPA exceptions with MOVS/LDM returns vs reference");
    free(main_ram);free(image);
}
