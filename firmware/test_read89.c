// SPDX-License-Identifier: GPL-2.0-only
// Model the A32 two-way lookup before entering the real refill helper.
// Compare work counts, never infer MiSTer time from host/QEMU timings.
#define main firmware_main
#include "icebird.c"
#undef main
#define CHECK89(x) do { if (!(x)) fatal("Read89 line %d: %s\n",__LINE__,#x); } while (0)
enum { A89=0x00800000u, B89=A89^0x41000u, C89=A89^0x82000u,
       TABLE89=RAM+0x8000, PAGE89=RAM+4*MIB, TEST89=0x01800000u,
       MIRROR89=VRAM+6*MIB, LOOPS89=4096 };

static void conflicts89(void)
{
    const unsigned src[]={A89,B89,C89};
    CHECK89(rpc_entry(A89,1)==rpc_entry(B89,1) && rpc_entry(A89,1)==rpc_entry(C89,1));
    unsigned calls[2]={0},fills[2]={0},sums[2]={0};
    rpc_probe.active=1;
    unsigned hits=rpc_read_hits89;
    for (unsigned fast=0;fast<2;fast++) {
        cp15_write(0xee080f17,0);
        unsigned before=rpc_probe.read_fill;
        for (unsigned n=0;n<LOOPS89;n++) {
            for (unsigned k=0;k<3;k++) {
                uint32_t va=src[k], tag=rpc_tag(va), offset=(n*43u)&255;
                uint32_t phys=PAGE89+(va-A89)+4*offset;
                // Exercise live, modified backing after eviction.
                rpc_write32(va+4*offset,n*0x1234abcdu+k);
                struct mapping *m=rpc_entry(va,1),*alt=rpc_entry(va,RPC_READ_WAY);
                uint32_t *p;
                if (m->tag==tag) p=m->base;
                else if (alt->tag==tag) p=alt->base;
                else {
                    ++calls[fast];
                    if (fast) p=rpc_read_page88(tag);
                    else {
                        // v88: probe, then do a conventional checked load.
                        uint32_t pa;
                        CHECK89(plain_memory(physical(va,PEEK)));
                        p=mapped_word(va,1,&pa);
                    }
                }
                CHECK89(p && p+offset==word(phys,0) && p[offset]==n*0x1234abcdu+k);
                sums[fast]=sums[fast]*31u+p[offset];
                if (m->tag==tag)
                    CHECK89(mapped_pa[memmode][1][m-mappings[1]]==phys-4*offset);
            }
        }
        fills[fast]=rpc_probe.read_fill-before;
    }
    hits=rpc_read_hits89-hits;
    rpc_probe.active=0;
    CHECK89(sums[0]==sums[1] && calls[0]==3*LOOPS89 && fills[0]==calls[0]);
#ifndef RPC_NO_READ89
    CHECK89(calls[1]<calls[0]/2 && fills[1]<fills[0]/8 && calls[1]-hits==3);
#else
    CHECK89(calls[1]==calls[0] && fills[1]==fills[0] && !hits);
#endif
    printf("Read89 loads=%u helpers=%u->%u fills=%u->%u spare=%u cold=%u checksum=%08x\n",
           calls[0],calls[0],calls[1],fills[0],fills[1],hits,calls[1]-hits,sums[1]);
}

static void permissions89(void)
{
    unsigned fsr=sysreg[5],far=sysreg[6],pa,table=backing_page(TABLE89);
    mem_set_privilege(0);
    CHECK89(mapped_word(TABLE89,2,&pa)==word(TABLE89,1));
    CHECK89(!(rpc_entry(TABLE89,2)->tag&RPC_TRACKED));
    CHECK89(!rpc_read_page88(rpc_tag(TEST89)) && !table_used[table]);
    CHECK89(!rpc_read_page88(rpc_tag(TEST89)^1));
    CHECK89(!rpc_read_page88(rpc_tag(0x03200000)) && !rpc_read_page88(rpc_tag(0x01000000)));
    CHECK89(!rpc_read_page88(rpc_tag(0x01100000))); // device as L2 table
    CHECK89(!table_used[table] && !(rpc_entry(TABLE89,2)->tag&RPC_TRACKED));
    CHECK89(rpc_read_page88(rpc_tag(TEST89+1024))==word(PAGE89+1024,0));
    CHECK89((table_used[table]&1u) && (rpc_entry(TABLE89,2)->tag&RPC_TRACKED));
    mem_set_privilege(1);
    CHECK89(rpc_read_page88(rpc_tag(TEST89))==word(PAGE89,0));
    mem_set_privilege(0);
    CHECK89(!rpc_read_page88(rpc_tag(TEST89)));
    rpc_write8(TABLE89,0xf2); // grant USER
    CHECK89(rpc_read_page88(rpc_tag(TEST89))==word(PAGE89,0));
    rpc_write32(TABLE89,(PAGE89+4096)|0xff2);
    CHECK89(rpc_read_page88(rpc_tag(TEST89))==word(PAGE89+4096,0));
    mem_set_privilege(1);
    CHECK89(rpc_read_page88(rpc_tag(TEST89))==word(PAGE89+4096,0));
    cp15_write(0xee030f10,0);
    CHECK89(!rpc_read_page88(rpc_tag(TEST89)));
    cp15_write(0xee030f10,1);
    CHECK89(rpc_read_page88(rpc_tag(TEST89))==word(PAGE89+4096,0));
    rpc_batch.reference=1;
    CHECK89(!rpc_read_page88(rpc_tag(TEST89)));
    rpc_batch.reference=0;
    arm.event|=0x40;
    CHECK89(!rpc_read_page88(rpc_tag(TEST89)));
    arm.event&=~0x40;
    rpc_stream_mode(1);
    CHECK89(!rpc_read_page88(rpc_tag(TEST89)));
    rpc_stream_mode(0);
    CHECK89(sysreg[5]==fsr && sysreg[6]==far && !rpc_abort.pending);
}

static void mirrors89(void)
{
    // Make VRAM a real translation table, then write via a different mirror.
    rpc_write32(RAM+4*(TEST89>>20),MIRROR89|1);
    rpc_write32(VRAM,PAGE89|0xff2);
    CHECK89(rpc_read_page88(rpc_tag(TEST89))==word(PAGE89,0));
    CHECK89(table_used[backing_page(VRAM)]&1u);
    rpc_write32(VRAM,MIRROR89|0xff2);
    CHECK89(rpc_read_page88(rpc_tag(TEST89))==video);
    rpc_write32(MIRROR89,0xff2);
    CHECK89(rpc_read_page88(rpc_tag(TEST89))==image);
#ifndef RPC_NO_READ89
    // A cold epoch 0 must never match an entry from an earlier era.
    rpc_epoch89=0;
    CHECK89(rpc_read_page88(rpc_tag(TEST89))==image);
    rpc_epoch89=UINT32_MAX;
#endif
    video[0]=PAGE89|0xff2;
    cp15_write(0xee080f17,0);
    CHECK89(rpc_read_page88(rpc_tag(TEST89))==word(PAGE89,0));
}

static void large89(void)
{
    unsigned alt=RAM+0x4000;
    *word(alt+4*(TEST89>>20),1)=TABLE89|1;
    // A large page uses one AP field per 16 KiB, unlike small pages.
    for (unsigned i=0;i<16;i++) *word(TABLE89+4*i,1)=PAGE89|0xfd1;
    cp15_write(0xee020f10,alt);
    for (unsigned bank=0;bank<2;bank++) {
        mem_set_privilege(bank);
        for (unsigned off=0;off<65536;off+=1024) {
            uint32_t *p=rpc_read_page88(rpc_tag(TEST89+off));
            CHECK89(p==((bank || off>=16384) ? word(PAGE89+off,0) : NULL));
        }
    }
    cp15_write(0xee010f10,0x127c); // MMU off: TEST89 is a gap
    CHECK89(!rpc_read_page88(rpc_tag(TEST89)));
    CHECK89(rpc_read_page88(rpc_tag(PAGE89))==word(PAGE89,0));
    cp15_write(0xee010f10,0x127d);
    CHECK89(!rpc_read_page88(rpc_tag(PAGE89)));
    CHECK89(rpc_read_page88(rpc_tag(TEST89))==word(PAGE89,0));
    *word(RAM+4*(TEST89>>20),1)=0xc02;
    cp15_write(0xee020f10,RAM);
    CHECK89(rpc_read_page88(rpc_tag(TEST89))==image);
}

int main(void)
{
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    CHECK89(image && main_ram && video);
    arm_init(); prog32=1; arm_reset(CPUModel_SA110); cp_count=32;
    main_ram[RAM>>20]=RAM|0xc02;
    main_ram[A89>>20]=PAGE89|0xc02;
    main_ram[VRAM>>20]=VRAM|0xc02;
    main_ram[MIRROR89>>20]=MIRROR89|0xc02;
    main_ram[0x32]=0x03200c02; main_ram[0x10]=0x01000c02;
    main_ram[0x11]=0x03200001;
    main_ram[TEST89>>20]=TABLE89|1;
    *word(TABLE89,1)=PAGE89|0xfd2;
    for (unsigned i=0;i<3;i++) translations[i]=6;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    conflicts89();
    permissions89();
    mirrors89();
    large89();
    puts("PASS: Read89 collisions, live data, permissions, denied probes, RAM and VRAM tables");
    free(image); free(main_ram); free(video);
    return 0;
}
