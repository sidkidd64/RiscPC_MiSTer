// SPDX-License-Identifier: GPL-2.0-only
// Execute the exact Absolute file extracted by test_rma_tool.py. Synthetic
// SVC32 handler records arguments in guest RAM, supplies a sequence of
// OS results, and returns via SPSR. No firmware SWI interception.
#define main firmware_main
#include "icebird.c"
#undef main

enum { TARGET=128*1024, REQUEST=33*4096, RESP=0x3000, LOGS=0x4000, APP=0x8000 };
static uint32_t *ram;
static size_t length;
#define CHECK(x) do { if (!(x)) fatal("RMA tool check %d: %s\n",__LINE__,#x); } while (0)

static void trial(unsigned mode, unsigned scalar, unsigned before, unsigned after,
                  unsigned fail, const char *message)
{
    unsigned grow=before<TARGET && fail!=1 && fail!=2;
    unsigned expected[7], calls=0;
    uint32_t *answers=ram+RESP/4, *log=ram+LOGS/4;
    memset(answers,0,7*24);
    memset(log,0,7*32);
    for (unsigned phase=0;phase<2;phase++) {
        unsigned block=phase ? after : before;
        uint32_t *reply=answers+calls*6;
        expected[calls++]=0x2001e;
        reply[0]=5; reply[2]=block; reply[3]=block+4096;
        if (fail==1+phase*3) { reply[5]=0x10000000; break; }
        expected[calls++]=0x2005c;
        reply+=6;
        reply[0]=33*MIB; reply[1]=2*MIB; reply[2]=block;
        if (fail==2+phase*3) { reply[5]=0x10000000; break; }
        if (!phase && grow) {
            expected[calls++]=0x2002a;
            reply+=6;
            reply[1]=REQUEST;
            if (fail==3) reply[5]=0x10000000;
        }
    }
    expected[calls++]=0x20002;
    if (fail==6) answers[(calls-1)*6+5]=0x10000000;
    expected[calls++]=0x11;
    answers[(calls-1)*6+4]=1;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    arm.reg[15]=(APP+8)|(mode&16 ? 0 : 0x0c000000);
    arm.reg[16]=0xc0|mode;
    arm.reg[10]=RESP; arm.reg[11]=LOGS;
    rpc_batch.reference=scalar;
    rpc_batch.trace=0;
    swi_entries=32;
    CHECK(arm_exec()==200 && !arm.event);
    CHECK(PC==24 && swi_entries==32+calls && arm.reg[11]==LOGS+32*calls);
    unsigned markers=0;
    for (unsigned i=0;i<calls;i++,log+=8) {
        CHECK(log[7]==(0xef000000|expected[i]));
        switch (expected[i]) {
        case 0x2001e: CHECK(log[0]==5); break;
        case 0x2005c:
            CHECK(log[0]==1 && log[4]==0x70000007 && log[5]==markers);
            CHECK(log[2]==(markers ? after:before) && log[3]==log[2]+4096);
            markers++;
            break;
        case 0x2002a: CHECK(log[0]==1 && log[1]==REQUEST); break;
        case 0x20002:
            CHECK(log[0]>=APP && log[0]+strlen(message)<APP+length);
            CHECK(!memcmp((char *)ram+log[0],message,strlen(message)));
            break;
        case 0x11: CHECK(!log[0] && !log[1] && !log[2]); break;
        }
    }
}

int main(int argc,char **argv)
{
    static const uint32_t vector[]={
        0xe51ec004, // LDR r12,[lr,#-4]
        0xe8ab107f, // STMIA r11!,{r0-r6,r12}
        0xe8ba030f, // LDMIA r10!,{r0-r3,r8,r9}
        0xe3580001, // CMP r8,#1
        0x0afffffe, // BEQ . (OS_Exit)
        0xe168f009, // MSR SPSR_f,r9
        0xe1b0f00e  // MOVS pc,lr
    };
    CHECK(argc==2);
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    CHECK(image && main_ram && video);
    ram=main_ram+MIB/4;
    FILE *file=fopen(argv[1],"rb");
    CHECK(file);
    length=fread(ram+APP/4,1,4096,file);
    CHECK(length && length<4096 && feof(file) && !fclose(file));
    memcpy(ram+2,vector,sizeof vector);
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=1;
    arm_reset(CPUModel_SA110);
    main_ram[0]=(RAM+MIB)|0xc02;
    watch_ram=1;
    cp_count=32;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    rpc_input_reset();
    rpc_realtime=1;
    for (unsigned mode=0;mode<=16;mode+=16)
    for (unsigned ref=0;ref<2;ref++) {
        trial(mode,ref,0,REQUEST-4,0,"RMAReady OK");
        trial(mode,ref,TARGET-4,TARGET,0,"RMAReady OK");
        trial(mode,ref,TARGET,TARGET,0,"RMAReady OK");
        trial(mode,ref,TARGET+4,TARGET+4,0,"RMAReady OK");
        trial(mode,ref,0,TARGET-4,0,"RMAReady - largest");
        for (unsigned i=1;i<=6;i++)
            trial(mode,ref,0,TARGET,i,i==3 ? "RMAReady - RISC" :
                  i==6 ? "RMAReady OK" : "RMAReady - RMA query");
    }
    free(video); free(main_ram); free(image);
    puts("PASS: RMAReady, 44 USR26/32 trials, SWI markers, single growth, no-op, failures, exit");
    return 0;
}
