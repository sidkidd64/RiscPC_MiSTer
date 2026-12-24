// SPDX-License-Identifier: GPL-2.0-only
// Model the 0x021ab0xx desktop hot page losing its fetch slot at profile
// end. No ROM, workload-specific shortcut or host write to live code.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(x) do { if (!(x)) fatal("Desktop retry line %d: %s\n",__LINE__,#x); } while (0)
enum { EXEC=0x021ab000, ALIAS=0x014ab000, RAM_A=RAM+MIB, RAM_B=RAM+2*MIB,
       PAGE=(MIB+(EXEC&(MIB-1)))>>10, BLOCKS=52, LAST=BLOCKS-1 };

static void map_exec(unsigned desc)
{
    rpc_write32(RAM+(EXEC>>20)*4,desc);
    invalidate_mappings();
}

// A lookup on an evicted hint never updates the guest, the CPU's
// currently selected privilege bank, translation caches or page marks.
static void check_banks(const uint32_t *a)
{
    static unsigned char pages[sizeof table_used];
    for (unsigned bank=0;bank<2;bank++) {
        mem_set_privilege(!bank);
        for (unsigned ap=0;ap<4;ap++) {
            map_exec(RAM_A|2|(ap<<10));
            uint32_t state[sizeof sysreg/sizeof(*sysreg)];
            memcpy(state,sysreg,sizeof state);
            memcpy(pages,table_used,sizeof pages);
            uint32_t key=EXEC|2|bank;
            const uint32_t *expect=ap>=2 || (bank && ap==1) ? a : NULL;
            REQUIRE(probe_backing(key,(uintptr_t)a)==expect);
            REQUIRE(!memcmp(sysreg,state,sizeof state) && memmode==!bank);
            REQUIRE(!memcmp(pages,table_used,sizeof pages) && mappings==grants[!bank]);
            REQUIRE(!rpc_entry(EXEC,0)->tag && !rpc_entry(EXEC,1)->tag);
        }
    }
    map_exec(RAM_B|0xc02);
    REQUIRE(!probe_backing(EXEC|2,(uintptr_t)a) && probe_map.remapped==1);
    map_exec(VRAM|0xc02);
    REQUIRE(!probe_backing(EXEC|2,(uintptr_t)a) && probe_map.vram==1);
    map_exec(0x03200c02); // IOMD, no device read permitted
    REQUIRE(!probe_backing(EXEC|2,(uintptr_t)a) && probe_map.other==1);
    map_exec(RAM_A|0xc02);
    table_used[PAGE]=1;
    REQUIRE(!probe_backing(EXEC|2,(uintptr_t)a) && probe_map.table==1);
    table_used[PAGE]=0;
}
static void run(unsigned i,unsigned delta)
{
    arm.reg[10]=EXEC+16*i;
    arm.reg[15]=arm.reg[10]+8;
    arm.reg[0]=0;
    for (unsigned j=0;j<20;j++)
        REQUIRE(arm_exec()==200 && !arm.event && PC==EXEC+16*i);
    REQUIRE(arm.reg[0]==1000*delta);
}

// Exercise every A32 snapshot length ending on the last word of a
// permission quarter. A linked one-word stub jumps to the mutable body.
// Replacing any one opcode, including the final branch, changes r0.
static void snapshots(void)
{
    watch_ram=0;
    rpc_reset_translations();
    arm.reg[11]=EXEC+128;
    arm.reg[12]=EXEC+256;
    rpc_write32(ALIAS+128,0xe1a0f00a); // MOV pc,r10
    rpc_write32(ALIAS+256,0xe2800008); // ADD r0,r0,#8
    rpc_write32(ALIAS+260,0xe1a0f00b); // MOV pc,r11
    for (unsigned n=1;n<=24;n++) {
        unsigned offset=1024-4*n;
        arm.reg[10]=EXEC+offset;
        for (unsigned i=0;i<n;i++)
            rpc_write32(ALIAS+offset+4*i,i==n-1 ? 0xe1a0f00b : 0xe2800001);
        for (unsigned p=0;p<n;p++) {
            for (unsigned j=0;j<20;j++) {
                arm.reg[15]=arm.reg[11]+8;
                arm.reg[0]=0;
                REQUIRE(arm_exec()==200 && !arm.event);
            }
            unsigned addr=ALIAS+offset+4*p;
            int branch=p==n-1;
            rpc_write8(addr,branch ? 12 : 7); // MOV pc,r12 or ADD #7
            unsigned lap=1+n+(branch ? 2 : 0), sum=0;
            for (unsigned i=0;i<200;i++) {
                unsigned k=i%lap;
                if (k && k<n) sum+=k==p+1 ? 7 : 1;
                if (k==n+1) sum+=8;
            }
            arm.reg[15]=arm.reg[11]+8;
            arm.reg[0]=0;
            REQUIRE(arm_exec()==200 && !arm.event && arm.reg[0]==sum);
            rpc_write8(addr,branch ? 11 : 1);
        }
    }
    puts("PASS: all 300 one-word edits in 1..24-word linked snapshots at the grant edge");
}

int main(void)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    REQUIRE(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=1;
    arm_reset(CPUModel_SA110); updatemode(0x13); arm.reg[16]=0xd3;
    rpc_batch.trace=0; cp_count=32; rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    main_ram[RAM>>20]=RAM|0xc02;
    main_ram[EXEC>>20]=main_ram[ALIAS>>20]=RAM_A|0xc02;
    cp15_write(0xee020f10,RAM); cp15_write(0xee030f10,1); cp15_write(0xee010f10,0x107d);
    watch_ram=1;
    const uint32_t *a=main_ram+PAGE*256;
    check_banks(a);
    mem_set_privilege(1);
    const uint32_t code[]={0xe2800001,0xe0211000,0xe2822003,0xe1a0f00a};
    for (unsigned i=0;i<BLOCKS;i++) for (unsigned j=0;j<4;j++)
        rpc_write32(ALIAS+16*i+4*j,code[j]);
    for (unsigned i=0;i<BLOCKS;i++) run(i,1);
    rpc_write32(ALIAS,code[0]); // revoke all 52 descriptors at once
    REQUIRE(!watched[PAGE]);
    invalidate_mappings();
    REQUIRE(!rpc_entry(EXEC,0)->tag);
    unsigned n=0;
    for (unsigned i=0;i<BLOCKS;i++) {
        unsigned hits=i==LAST ? 33 : REWATCH_MIN;
        for (unsigned j=0;j<hits;j++) probe_target(n++,rpc_tag(EXEC),EXEC+16*i+8,(uintptr_t)a);
    }
    unsetenv("RISCPC_REWATCH");
    unsigned armed=probe_rewatch(n);
    REQUIRE(probe_map.walked==BLOCKS && !probe_map.cached && !rpc_entry(EXEC,0)->tag);
#if defined(__arm__) && defined(RPC_REQUIRE_NATIVE)
    REQUIRE(armed==REWATCH_MAX && watched[PAGE]);
    int found=0;
    for (struct rpc_watch *w=watched[PAGE];w;w=w->next)
        if (w->regions&rpc_watch_bit(16*LAST)) found++;
    REQUIRE(found==1); // most frequent PC outranks earlier cold entries
#else
    (void)armed;
#endif
    run(LAST,1);
    rpc_write8(ALIAS+16*LAST,7);
    REQUIRE(!watched[PAGE]);
    run(LAST,7);
    puts("PASS: desktop bank permissions, no MMIO or grants, evicted code, ranked cap and SMC");
    snapshots();
    free(image); free(main_ram); free(video);
    return 0;
}
