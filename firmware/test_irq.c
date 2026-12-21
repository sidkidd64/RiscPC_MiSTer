// SPDX-License-Identifier: GPL-2.0-only
// Alternate USR26 and USR32. Force frequent timer IRQs, store IRQRQA
// via the MMIO decoder, and conditionally execute SWIs and exception
// returns near a 1 KiB fetch boundary. Compare with the v46b tracer.
#define main firmware_main
#include "icebird.c"
#undef main
int main(void) {
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    arm_init(); arm_reset(CPUModel_SA110); prog32=debugger_hook_active=1;
    image[2]=0xe2866001; image[3]=0xe1b0f00e;
    image[6]=0xe5823014; image[7]=0xe2811001; image[8]=0xe25ef004;
    unsigned base=0x3f0/4;
    image[base+0]=0xe2900001; // ADDS r0,r0,#1
    image[base+1]=0xe3100007; // TST r0,#7
    image[base+2]=0x02844001; // ADDEQ r4,#1
    image[base+3]=0x12855001; // ADDNE r5,#1
    image[base+4]=0x0f000006; // SWIEQ 6
    image[base+5]=0xeafffff9; // B base
    unsigned digest=0xd0125ea8u;
    for(unsigned i=0;i<2;++i){
        arm_reset(CPUModel_SA110);
        updatemode(i ? 0x10 : 0);
        arm.reg[15]=base*4+8;
        arm.reg[16]=i?0x10:0;
        arm.reg[2]=0x03200000; arm.reg[3]=0x20;
        bank_a.mask=0x20;
        clocks[0].count=0;clocks[0].reload=1;
        for(unsigned j=0;j<6000;++j) {
            if(arm_exec()!=200) fatal("short batch\n");
            digest=(digest*31)^current;
            digest=(digest*31)^last_op;
            digest=(digest*31)^arm.mode;
            digest=(digest*31)^arm.event;
            digest=(digest*31)^bank_a.status;
            digest=(digest*31)^clocks[0].expiries;
            for(unsigned k=0;k<17;++k) digest=(digest*31)^arm.reg[k];
        }
        printf("digest=%08x steps=%llu IRQ=%u SWI=%u guest = %u %u %u %u %u\n",digest,steps,irq_entries,swi_entries,arm.reg[0],arm.reg[1],arm.reg[4],arm.reg[5],arm.reg[6]);
    }
    if (digest != 0x59b69318u || irq_entries != 23999 || swi_entries != 46560 ||
        steps != 2400000) fatal("IRQ or SWI mismatch\n");
    puts("PASS: USR26/32, 23999 IRQs and 46560 SWIs across timer boundaries");
    free(image); free(main_ram); free(video);
}
