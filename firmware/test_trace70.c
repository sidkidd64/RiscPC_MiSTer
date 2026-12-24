// SPDX-License-Identifier: GPL-2.0-only
// Exercise the entire trace gate against a synthetic heap, including the
// application postmortem that can bypass Wimp_ReportError.
#define main firmware_main
#include "icebird.c"
#undef main
#define OK(x) do { if (!(x)) fatal("Trace check %d: %s\n",__LINE__,#x); } while (0)
static void observe(unsigned call,unsigned r0,unsigned r1,unsigned r3)
{
    arm.reg[0]=r0; arm.reg[1]=r1; arm.reg[3]=r3;
    ARMState cpu;
    memcpy(&cpu,&arm,sizeof arm);
    rpc_memory_swi(call);
    OK(!memcmp(&cpu,&arm,sizeof arm) && !io_count && !arm.event);
}
int main(void)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB);
    OK(image && main_ram);
    image[(0x0faf2c+16)/4]=image[(0x10e63c+16)/4]=64;
    memcpy((uint8_t*)image+0x0faf2c+64,"WindowManager",14);
    memcpy((uint8_t*)image+0x10e63c+64,"Desktop",8);
    unsetenv("RISCPC_RMA_TRACE"); configure_machine(0,1,0); OK(!rpc_trace70);
    setenv("RISCPC_RMA_TRACE","1",1);
    configure_machine(0,0,0); OK(!rpc_trace70);
    configure_machine(0,1,1); OK(!rpc_trace70);
    configure_machine(0,1,0); OK(rpc_trace70);
    sysreg[2]=RAM; sysreg[3]=1; mmu=1;
    main_ram[33]=(RAM+MIB)|0xc02;
    uint32_t *h=main_ram+MIB/4;
    h[0]=0x70616548; h[1]=0; h[2]=8192; h[3]=65536;
    rpc_realtime=1;
    rpc_memory_interval(640,480,8);
    OK(!trace70.reports);
    wimp_init=1;
    rpc_rma_sample("wimp",1);
    OK(trace70.reports==1 && trace70.previous.largest==57340);
    rpc_memory_interval(640,480,8);
    rpc_memory_interval(640,480,8);
    OK(trace70.reports==2);
    rpc_batch.completed=10000000;
    h[2]=16384;
    observe(0x1e,6,0,8192);
    OK(trace70.requests==1 && trace70.previous.free_bytes==49152);
    observe(0x1e,13,0,0xfffff000);
    OK(trace70.requests==1);
    observe(0x2a,1,4096,0);
    OK(trace70.changes==1);
    rpc_memory_interval(320,256,2);
    rpc_memory_interval(640,480,8);
    unsigned n=trace70.reports;
    rpc_stream_active=1; h[2]=32768;
    for (unsigned i=0;i<5000;i++) {
        rpc_batch.completed+=200000;
        observe(0x1e,6,0,8192); rpc_memory_interval(640,480,8);
    }
    OK(trace70.reports==n);
    rpc_stream_active=0;
    arm.reg[4]=0x70000007; arm.reg[2]=32764;
    for (unsigned phase=0;phase<=1;phase++) {
        arm.reg[5]=phase; observe(0x5c,1,0,32768);
    }
    OK(trace70.helper==2 && trace70.reports==n+2);
    unsigned text=33*MIB+0x800;
    strcpy((char*)h+0x800,"The area of memory reserved for relocatable modules is full.\r"
           "Postmortem requested\r20028 in function set_mode");
    arm.reg[12]=0x20002;
    observe(0x71,text,0,0);
    OK(rpc_text_reported==(RPC_TEXT_RMA|RPC_TEXT_POSTMORTEM|RPC_TEXT_MODE) && trace70.previous.largest==32764);
    OK(trace70.reports==n+3);
    arm.reg[10]=0x20002;
    observe(0x6f,text,0,0);
    OK(trace70.reports==n+3);
    rpc_trace70=0;
    observe(0x1e,6,0,65536);
    OK(trace70.requests==5001);
    free(main_ram); free(image);
    puts("PASS: direct, indirect SWIs, RMA transitions, output diagnosis, stream and profile gates");
    return 0;
}
