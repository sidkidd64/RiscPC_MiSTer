// SPDX-License-Identifier: GPL-2.0-only
// Exception entry, guest return, and trace shutdown for the UniBoot
// operation. A guest fixture controls V independently of the monitor.
#define main firmware_main
#include "icebird.c"
#undef main
#define OK(x) do { if (!(x)) fatal("Auto return line %d: %s\n",__LINE__,#x); } while (0)
static void trial(unsigned mode,int ref,int fail,int enabled)
{
    rpc_batch.reference=ref;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    arm.reg[15]=0x8008 | (mode==USER ? 0x0c000000 : 0);
    arm.reg[16]=0xc0|mode;
    arm.reg[0]=1;
    arm.reg[1]=135168;
    memset(&add71,0,sizeof add71);
    swi_entries=32;
    rpc_trace70=enabled;
    rpc_batch.trace=0;
    rpc_batch.completed=1000000;
    // The test handler controls the returned V flag in SPSR_svc.
    image[2]=fail ? 0xe368f201 : 0xe368f000; // MSR SPSR_f,#V / #0
    image[3]=0xe1b0f00e;
    image[0x8000/4]=0xef02002a;
    image[0x8004/4]=0x628f0028;
    image[0x8008/4]=0xeafffffe;
    rpc_reset_translations();
    invalidate_mappings();
    OK(arm_exec()==200 && steps==1000200 && !arm.event);
    OK(swi_entries==33 && PC==0x8008 && arm.mode==mode);
    OK(arm.reg[0]==(fail ? 0x8034 : 1));
    OK(!rpc_batch.trace && !add71.resume && add71.seen==enabled);
}
int main(void)
{
    image=calloc(1,ROM_WINDOW);
    main_ram=calloc(1,128*MIB);
    video=calloc(1,2*MIB);
    OK(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init();
    prog32=debugger_hook_active=1;
    rpc_rom_base=image;
    rpc_rom_bytes=ROM_WINDOW;
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    for (unsigned mode=0;mode<=16;mode+=16)
        for (int ref=1;ref>=0;--ref)
            for (int fail=0;fail<=1;++fail)
                for (int enabled=0;enabled<=1;++enabled)
                    trial(mode,ref,fail,enabled);
    add71.resume=0x8004;
    add71.deadline=steps;
    rpc_rma_return71(0x8008,0x628f0028);
    OK(!add71.resume);
    puts("PASS: RMA SWI return, V set/clear, USR26/32, scalar, native and timeout");
    free(image);free(main_ram);free(video);
    return 0;
}
