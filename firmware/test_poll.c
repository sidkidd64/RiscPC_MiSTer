// SPDX-License-Identifier: GPL-2.0-only
// Timer-latch polling in a small synthetic guest. Both builds run this
// same source, with the original 100-step device boundaries and no disk.
#define main firmware_main
#include "icebird.c"
#undef main
enum { START=0x038008e4, WINDOWS=6000, COUNT=200*WINDOWS };
static struct poll_state {
    uint32_t regs[17],pc,op,mode,event,count,snapshot,accesses;
} saved[WINDOWS];
static struct poll_state sample(void)
{
    struct poll_state s={.pc=current,.op=last_op,.mode=arm.mode,.event=arm.event,
                         .count=clocks[0].count,.snapshot=clocks[0].snapshot,
                         .accesses=timer_accesses};
    memcpy(s.regs,arm.reg,sizeof s.regs);
    return s;
}
static void reset_poll(unsigned reference)
{
    arm_reset(CPUModel_SA110);
    updatemode(16|SUPERVISOR);
    memset(arm.reg,0,17*sizeof(uint32_t));
    arm.reg[15]=START+8;
    arm.reg[16]=0xd3;
    arm.reg[0]=0x03200000;
    arm.reg[1]=10;
    rpc_batch.reference=reference;
    rpc_batch.completed=rpc_batch.done=rpc_batch.boundary=rpc_batch.trace=0;
    rpc_realtime=0;
    timer_accesses=24;
    clocks[0]=(struct countdown){19999,19999,0,0};
    clocks[1]=(struct countdown){65535,65535,0,0};
#ifdef RPC_BOOT_POLL
    boot_timer.enabled=1;
    boot_timer.laps=0;
    rpc_batch.boot_poll=0;
#endif
}
static uint32_t checksum(struct poll_state s)
{
    uint32_t h=s.pc^s.op^s.count^(s.snapshot<<16)^s.accesses;
    for (unsigned i=0;i<17;i++) h=h*31u+s.regs[i];
    return h;
}
int main(int argc,char **argv)
{
    static const uint32_t code[]={
        0xe580104c,0xe5d03040,  // latch T0, read the initial byte
        0xe580104c,0xe5d02040,  // latch again, read next sample
        0xe1520003,0x0afffffb,  // CMP r2,r3 / BEQ poll
        0xe2844001,0xeafffff7   // record a change, start over
    };
    image=calloc(1,ROM_WINDOW);
    main_ram=calloc(1,128*MIB);
    video=calloc(1,2*MIB);
    if (!image || !main_ram || !video) fatal("Allocation failed\n");
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=1;
    arm_reset(CPUModel_SA110);
    cp_count=32;
    main_ram[START>>20]=0xc02;
    main_ram[0x32]=0x03200c02;
    memcpy(image+(START%MIB)/4,code,sizeof code);
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    for (unsigned fast=0;fast<2;fast++) {
        reset_poll(!fast);
        for (unsigned i=0;i<WINDOWS;i++) {
            if (arm_exec()!=200 || arm.event || steps!=(i+1)*200u)
                fatal("Timer boundary at window %u\n",i);
            struct poll_state now=sample();
            if (!fast) saved[i]=now;
            else if (memcmp(&now,saved+i,sizeof now))
                fatal("Timer mismatch at window %u pc=%08x r4=%u hash=%08x expected=%08x\n",
                       i,current,arm.reg[4],checksum(now),checksum(saved[i]));
        }
    }
    puts("PASS: 6000 paired boot timer windows, latch, byte, flags and branch");
    if (argc==2 && !strcmp(argv[1],"--bench")) {
        reset_poll(0);
        unsigned native=rpc_batch.translated;
        uint64_t start=rpc_now();
        for (unsigned i=0;i<WINDOWS;i++) arm_exec();
        uint64_t elapsed=rpc_now()-start;
        struct poll_state now=sample();
        uint32_t digest=checksum(now);
        if (digest!=0x37069b82u || !elapsed || steps!=COUNT || memcmp(&now,saved+WINDOWS-1,sizeof now) ||
            clocks[0].count!=8000 || arm.reg[4]<11000)
            fatal("Timer result pc=%08x r4=%u count=%u digest=%08x\n",
                   current,arm.reg[4],clocks[0].count,digest);
        unsigned repeated=0;
#ifdef RPC_BOOT_POLL
        repeated=4*boot_timer.laps;
        if (repeated<COUNT*3/4 || repeated>COUNT) fatal("Timer coverage %u\n",repeated);
#endif
        printf("Synthetic poll MIPS=%.2f native=%.1f%% steps=%u digest=%08x repeated=%u\n",
               2.0*COUNT/elapsed,100.0*(rpc_batch.translated-native)/COUNT,COUNT,digest,repeated);
    }
    free(image);free(main_ram);free(video);
    return 0;
}
