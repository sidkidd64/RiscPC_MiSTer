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

// A guest mixer can leave IRQ asserted with I set throughout a long loop.
// Compare every 200-instruction slice with the unmodified exception path.
enum { HELD, ALSO_FIQ, ACK, UNMASK, CARRY, TOP };
struct irq_state {
    uint32_t regs[17], pc, op, mode, psr, event, entries, status;
};
static void held_trial(unsigned wide, unsigned kind, unsigned count)
{
    struct irq_state expected={0};
    for (unsigned run=0;run<2;run++) {
        arm_reset(CPUModel_SA110);
        updatemode(wide ? 0x13 : 3);
        arm.reg[0]=count;
        arm.reg[2]=0x03200000;
        arm.reg[3]=0x20;
        arm.reg[9]=kind==CARRY ? 0x03fffff8 : kind==TOP ? 0x03ffffe0 :
                   kind==ACK ? 0x900 : wide ? 0x918 : 0x910;
        arm.reg[15]=0x808 | (wide ? 0 : 0x0c000003);
        arm.reg[16]=wide ? 0xd3 : 3;
        rpc_batch.reference=!run;
        rpc_batch.trace=0;
        bank_a.mask=bank_a.status=0x20;
        bank_f.mask=kind==ALSO_FIQ ? IOMD_FIQ_FORCE_BIT : 0;
        bank_b.mask=bank_b.status=0;
        keyboard.status=K_ENABLE;
        keyboard.ready_ticks=2;
        sync_lines();
        unsigned native=rpc_batch.translated, entries=irq_entries;
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps!=before+200 || keyboard.ready_ticks ||
            !(keyboard.status & K_EMPTY)) fatal("Held IRQ timer boundary\n");
        struct irq_state now={.pc=current,.op=last_op,.mode=arm.mode,
            .psr=arm.spsr[IRQ],.event=arm.event,.entries=irq_entries-entries,
            .status=bank_a.status};
        memcpy(now.regs,arm.reg,sizeof now.regs);
        if (!run) expected=now;
        else if (memcmp(&now,&expected,sizeof now))
            fatal("Held IRQ mismatch wide=%u kind=%u count=%u pc=%08x/%08x\n",
                  wide,kind,count,now.pc,expected.pc);
        unsigned delta=rpc_batch.translated-native;
        if ((!run || kind==ALSO_FIQ) && delta) fatal("Unexpected masked native run\n");
        if (kind==HELD && (now.event!=1 || now.entries))
            fatal("Lost or serviced masked IRQ\n");
        if (kind==ALSO_FIQ && now.event!=3) fatal("Lost simultaneous FIQ\n");
        if (kind==ACK && count<48 && (now.event || now.entries)) fatal("IRQ acknowledge\n");
        if (kind>=UNMASK && count<45 && now.entries!=1) fatal("Missing delayed IRQ\n");
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
        if (run && kind==HELD && count>=1064 && delta<160)
            fatal("Masked loop stayed scalar wide=%u native=%u\n",wide,delta);
#endif
    }
}

// Two indirect destinations in SVC26 require real links (no in-body B
// loop). Also warm the SVC32 alias of the last 26-bit page before taking
// a masked SVC26 branch there. The width is part of every link key.
static void held_links(unsigned wide)
{
    unsigned pc=wide ? 0x03ffffe0 : 0x940;
    arm_reset(CPUModel_SA110);
    updatemode(wide ? 0x13 : 3);
    arm.reg[0]=0;
    arm.reg[8]=wide ? 0 : 0x950;
    arm.reg[9]=pc;
    arm.reg[15]=(pc+8) | (wide ? 0 : 0x0c000003);
    arm.reg[16]=wide ? 0xd3 : 3;
    rpc_batch.reference=rpc_batch.trace=0;
    bank_a.mask=bank_a.status=0x20;
    bank_f.mask=bank_b.mask=bank_b.status=0;
    sync_lines();
    unsigned entries=irq_entries;
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    unsigned chains=rpc_batch.chains;
#endif
    for (unsigned j=1;j<=32;j++) {
        unsigned long long before=steps;
        if (arm_exec()!=200 || steps!=before+200 || PC!=pc || arm.event!=1 ||
            arm.mode!=(wide ? 0x13 : 3) || irq_entries!=entries ||
            arm.reg[wide ? 8 : 0]!=j*(wide ? 175 : 100))
            fatal("Held IRQ link state wide=%u j=%u pc=%08x\n",wide,j,PC);
    }
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    if (rpc_batch.chains-chains<(wide ? 400u : 1600u))
        fatal("Missing masked links wide=%u chains=%u\n",wide,rpc_batch.chains-chains);
#endif
}

// While the line is quiet, the same guest address must never acquire
// a 26-bit native body. A later masked chain could otherwise enter it.
static void quiet_top(void)
{
    arm_reset(CPUModel_SA110);
    updatemode(3);
    arm.reg[8]=0;
    arm.reg[9]=0x03ffffe0;
    arm.reg[15]=(arm.reg[9]+8) | 0x0c000003;
    arm.reg[16]=3;
    bank_a.mask=bank_b.mask=bank_f.mask=0;
    sync_lines();
    unsigned native=rpc_batch.translated;
    for (unsigned j=1;j<=32;j++) {
        if (arm_exec()!=200 || PC!=arm.reg[9] || arm.mode!=3 || arm.event ||
            arm.reg[8]!=j*175 || rpc_batch.translated!=native)
            fatal("Quiet SVC26 top page j=%u pc=%08x\n",j,PC);
    }
}

static void masked_irq(void)
{
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    // Leave the exception handler at a stable PC after acknowledging.
    image[8]=0xeafffffe;
    image[0x800/4]=0xe2944001; // ADDS r4,r4,#1
    image[0x804/4]=0xe0255084; // EOR r5,r5,r4,LSL #1
    image[0x808/4]=0xe2500001; // SUBS r0,r0,#1
    image[0x80c/4]=0x1afffffb; // BNE loop
    image[0x810/4]=0xe2866001; // ADD r6,r6,#1
    image[0x814/4]=0xe1a0f009; // MOV pc,r9
    image[0x900/4]=0xe5823014; // STR r3,[r2,#0x14]
    image[0x904/4]=0xeafffffe;
    image[0x910/4]=0xe337f003; // TEQP r7,#3 (unmask, SVC26)
    image[0x918/4]=0xe321f053; // MSR CPSR_c,#0x53 (unmask, SVC32)
    image[0x940/4]=image[0x950/4]=0xe2800001; // ADD r0,r0,#1
    image[0x944/4]=0xe1a0f008; // MOV pc,r8
    image[0x954/4]=0xe1a0f009; // MOV pc,r9
    // The top 26-bit page aliases ROM. A final increment after MOV pc
    // or a sequential ADD can carry across bit 25 and clear I and F.
    for (unsigned i=0xfffe0/4;i<0xffffc/4;i++) image[i]=0xe2888001;
    image[0xffffc/4]=0xe1a0f009; // MOV pc,r9 (after the SVC26 carry)
    main_ram[0]=main_ram[0x3f]=0xc02;
    main_ram[0x32]=0x03200c02;
    cp_count=32;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    held_links(0);
    for (unsigned wide=0;wide<2;wide++) {
        for (unsigned i=0;i<96;i++) held_trial(wide,HELD,1000+i);
        held_trial(wide,ALSO_FIQ,1000);
        for (unsigned kind=ACK;kind<=(wide ? UNMASK : TOP);kind++) {
            if (kind==CARRY) {
                held_links(1);
                quiet_top();
            }
            for (unsigned i=1;i<=51;i++) held_trial(wide,kind,i);
        }
    }
    puts("PASS: masked IRQ loops, simultaneous FIQ, MMIO ack, unmask, 26-bit PC carry");
    puts("PASS: masked SVC26 link targets and SVC32 alias of the last 26-bit page");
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
    masked_irq();
    free(image); free(main_ram); free(video);
}
