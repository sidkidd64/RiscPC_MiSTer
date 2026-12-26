// SPDX-License-Identifier: GPL-2.0-only
// A linked target executes from a mirror of the VRAM aperture. All
// destructive stores use a *different* mapping from the fetch mapping.
#define main firmware_main
#include "icebird.c"
#undef main
#define CHECK83(c) do { if (!(c)) fatal("Watch83 line %d: %s\n",__LINE__,#c); } while (0)
enum { START=0x01000000, EXEC=0x01400000, A83=0x100, B83=0x748,
       PAGE83=(RPC_RAM_MAX>>10)+1, OFFSET83=0x400 };

static void run83(unsigned slices,unsigned delta)
{
    unsigned before=arm.reg[0];
    for (unsigned i=0;i<slices;i++) {
        CHECK83(arm_exec()==200 && !arm.event && PC==START+A83);
        before+=delta*25;
        CHECK83(arm.reg[0]==before);
    }
}

#ifdef RPC_WATCH83
static void guards83(void)
{
    // Both banks have pre-existing tracked write grants. Neither a
    // decoded nor native store may bypass the first scalar invalidation.
    for (unsigned bank=0;bank<2;bank++) {
        mem_set_privilege(bank);
        uint32_t va=VRAM+12*MIB+B83;
        struct mapping *m=rpc_entry(va,2);
        CHECK83(m->tag==(rpc_tag(va)|RPC_TRACKED));
        CHECK83(m->base==video+OFFSET83/4);
        CHECK83(!rpc_vram_write(va,3,1,START+A83));
        CHECK83(!rpc_vram_write(va,3,0,START+A83));
        CHECK83(!rpc_vram_stm(3,va,START+A83));
        CHECK83(!rpc_pixel_write(m->base,va,3,START+A83));
        CHECK83(!rpc_pixel_write(m->base,va,3,(START+A83)|1));
        CHECK83(!rpc_stm_page80(3,va,START+A83,m->base));
    }
}

static void negative83(const uint32_t *copy)
{
    unsigned pc=EXEC+B83;
    const uint32_t *t=NULL,*base=video+OFFSET83/4;
    struct rpc_watch w={0};
    rpc_stream_mode(1);
    rpc_write32(pc,copy[0]);
    rpc_watch_linear(&w,base,&t);
    CHECK83(!t && !w.prev && w.revoked==base);
    // Absent fetch, changed final opcode, identical remap to a different
    // quarter, or a page-table marker all forbid a watch.
    CHECK83(!rpc_arm_video83(&w,&t,base,copy,pc,4));
    CHECK83(rpc_fetch_page(pc)==base);
    rpc_write8(pc+12,0xff);
    CHECK83(!rpc_arm_video83(&w,&t,base,copy,pc,4));
    rpc_write32(pc+12,copy[3]);
    rpc_write32(RAM+(EXEC>>20)*4,(VRAM+MIB)|0xc02);
    for (unsigned i=0;i<4;i++) rpc_write32(pc+4*i,copy[i]);
    const uint32_t *other=rpc_fetch_page(pc);
    CHECK83(other==base+MIB/4);
    CHECK83(!rpc_arm_video83(&w,&t,base,copy,pc,4));
    CHECK83(!rpc_arm_video83(&w,&t,other,copy,pc,4));
    rpc_write32(RAM+(EXEC>>20)*4,(VRAM+2*MIB)|0xc02);
    CHECK83(rpc_fetch_page(pc)==base);
    CHECK83(descriptor(VRAM+B83,0)==copy[0]);
    CHECK83(!rpc_arm_video83(&w,&t,base,copy,pc,4));
    CHECK83(!w.prev && !t && !watched[PAGE83]);
    rpc_write32(pc,copy[0]);
    CHECK83(rpc_fetch_page(pc)==base);
    CHECK83(rpc_arm_video83(&w,&t,base,copy,pc,4));
    CHECK83(t==base && w.prev && watched[PAGE83]==&w);
    // A trace or another linear body may reuse the same watched page.
    struct rpc_watch extra={0};
    const uint32_t *u=NULL;
    rpc_watch_code(&extra,base,&u);
    CHECK83(u==base && extra.prev && watched[PAGE83]==&extra);
    rpc_write8(VRAM+OFFSET83,1); // unrelated byte, all watches still drop
    CHECK83(!t && !u && !w.prev && !extra.prev && !watched[PAGE83]);
    CHECK83(rpc_arm_video83(&w,&t,base,copy,pc,4));
    rpc_unlink(&w); // eviction of the last owner before a policy change
    rpc_stream_mode(0);
    CHECK83(!watched[PAGE83] && !table_used[PAGE83]);
}
#endif

int main(void)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    CHECK83(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init(); prog32=debugger_hook_active=1;
    arm_reset(CPUModel_SA110); updatemode(0x13); arm.reg[16]=0xd3;
    rpc_batch.trace=0; cp_count=32; rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    main_ram[RAM>>20]=RAM|0xc02;
    main_ram[START>>20]=(RAM+MIB)|0xc02;
    main_ram[EXEC>>20]=(VRAM+2*MIB)|0xc02;
    for (unsigned i=0;i<8;i++) main_ram[(VRAM+2*i*MIB)>>20]=(VRAM+2*i*MIB)|0xc02;
    cp15_write(0xee020f10,RAM); cp15_write(0xee030f10,1); cp15_write(0xee010f10,0x127d);
    watch_ram=1;
    const uint32_t first[]={0xe2811001,0xe0222001,0xe2833003,0xe1a0f00a};
    const uint32_t second[]={0xe2800001,0xe0244000,0xe2855003,0xe1a0f00b};
    for (unsigned i=0;i<4;i++) {
        rpc_write32(START+A83+4*i,first[i]);
        rpc_write32(EXEC+B83+4*i,second[i]);
    }
    arm.reg[15]=(arm.reg[11]=START+A83)+8;
    arm.reg[10]=EXEC+B83;
    arm.reg[0]=0;
    run83(1024,1);
    CHECK83(!table_used[PAGE83]); // desktop remains on snapshots
    for (unsigned mirror=0;mirror<8;mirror++) {
        rpc_stream_mode(1);
        for (unsigned bank=0;bank<2;bank++) {
            mem_set_privilege(bank);
            rpc_write32(VRAM+12*MIB+B83,second[0]);
        }
        run83(2048,1);
#ifdef RPC_WATCH83
        CHECK83(watched[PAGE83] && table_used[PAGE83]==RPC_VIDEO_WATCH83);
        guards83();
        if (mirror==7) {
            // A simultaneous table marker must still invalidate the TLB.
            CHECK83(descriptor(VRAM+B83,0)==second[0]);
            CHECK83(table_used[PAGE83]==(RPC_VIDEO_WATCH83|1));
        }
#endif
        uint32_t va=VRAM+2*mirror*MIB+B83;
        if (mirror&1) rpc_write8(va,7);
        else rpc_write32(va,second[0]+6);
        CHECK83(!table_used[PAGE83]);
#ifdef RPC_WATCH83
        CHECK83(!watched[PAGE83]);
        if (mirror==7) CHECK83(!rpc_entry(EXEC+B83,0)->tag);
#endif
        run83(16,7); // stale code, even once, is observable
        rpc_stream_mode(0);
    }
    printf("VRAM samples=%u edges=%u unwatched=%u\n",rpc_trace80.samples,
           rpc_trace80.edges,rpc_trace80.untrusted);
#ifdef RPC_V83
    printf("Watch83 vram=%u armed=%u writes=%u\n",rpc_trace80.vram83,
           rpc_trace80.armed83,rpc_trace80.writes83);
#ifdef RPC_WATCH83
    CHECK83(rpc_trace80.armed83==8 && rpc_trace80.writes83==8);
    negative83(second);
#else
    CHECK83(!rpc_trace80.armed83 && !rpc_trace80.writes83);
#endif
#endif
    printf("PASS: VRAM fetch, eight mirrors, alias patches, digest=%08x\n",
           arm.reg[0]^arm.reg[2]^arm.reg[4]);
    free(image); free(main_ram); free(video);
    return 0;
}
