// SPDX-License-Identifier: GPL-2.0-only
// Alternate USR26 and USR32. Force frequent timer IRQs, store IRQRQA
// via the MMIO decoder, and conditionally execute SWIs and exception
// returns near a 1 KiB fetch boundary. Compare with the v46b tracer.
#define main firmware_main
#include "icebird.c"
#undef main
static void live_midpoint(void)
{
    arm_reset(CPUModel_SA110);
    bank_a.mask=bank_b.mask=0;
    arm.event=0;
    rpc_input_reset();
    rpc_batch.trace=0;
    rpc_realtime=rpc_pcm_live=1;
    if (!rpc_devices_idle()) fatal("expected quiet start\n");
    // Run from an already granted page. No idle instruction may be invented.
    image[256]=0xe2800001; // ADD r0,r0,#1
    image[257]=0xeafffffd; // B 0x400
    arm.reg[15]=0x408; arm.reg[0]=0;
    for (unsigned i=0;i<32;++i) arm_exec();
    if (arm.reg[0]!=3200 || !rpc_batch.quiet || current!=0x404)
        fatal("live run at 200 steps\n");

    // Enabling the keyboard at step 2 must still raise TX at step 101.
    image[260]=0xe1a00000;
    image[261]=0xe5c23008; // STRB r3,[r2,#8]
    image[262]=0xe5d24008; // LDRB r4,[r2,#8]
    image[263]=0xeafffffd;
    arm.reg[15]=0x418; arm.reg[2]=0x03200000; arm.reg[3]=K_ENABLE;
    keyboard.status=0;
    arm_exec();
    if (arm.reg[4]!=(K_ENABLE|K_EMPTY) || keyboard.ready_ticks)
        fatal("lost keyboard tick at 100\n");
    keyboard.ready_ticks=2; keyboard.status=K_ENABLE;
    arm_exec();
    if (arm.reg[4]!=(K_ENABLE|K_EMPTY) || keyboard.ready_ticks)
        fatal("lost keyboard ticks at 0/100\n");
    fdc.ticks=2;
    if (rpc_devices_idle()) fatal("pending FDC\n");
    fdc.ticks=0; rpc_ide.busy=1;
    if (rpc_devices_idle()) fatal("pending IDE\n");
    rpc_ide.busy=0; rpc_hid.count=1;
    if (rpc_devices_idle()) fatal("pending HID\n");
    puts("PASS: live 200-step runs, early MMIO, 100-step keyboard and device gates");
}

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
    live_midpoint();
    free(image); free(main_ram); free(video);
}
