// SPDX-License-Identifier: GPL-2.0-only
// Test both the translated pointer and the PA returned on a secondary hit.
// A correct value from the wrong physical alias can otherwise go unnoticed.
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(x) do { if (!(x)) fatal("Read grant check line %d\n",__LINE__); } while (0)

static void fill_sets(void)
{
    // Folded data hash, three distinct quarters per set. Toggling these
    // bits in pairs cancels the low byte of (va>>10)^(va>>16).
    unsigned seen[RPC_GRANTS]={0};
    for (unsigned bank=0;bank<2;bank++) {
        mem_set_privilege(bank);
        for (unsigned j=0;j<RPC_GRANTS;j++) {
            uint32_t a=RAM+4*MIB+1024*j, b=a^0x41000u, c=a^0x82000u;
            struct mapping *m=rpc_entry(a,1);
            REQUIRE(m==rpc_entry(b,1) && m==rpc_entry(c,1));
            unsigned i=m-mappings[1];
            REQUIRE(++seen[i]==bank+1);
            *word(a,1)=0x11440000u+j;
            *word(b,1)=0x22550000u+j;
            *word(c,1)=0x33660000u+j;
            REQUIRE(rpc_read32(a)==0x11440000u+j && rpc_read32(b)==0x22550000u+j);
            struct mapping *alt=rpc_entry(a,RPC_READ_WAY);
            REQUIRE(m->tag==rpc_tag(b) && alt->tag==rpc_tag(a));
            REQUIRE(!rpc_entry(a,0)->tag && !rpc_entry(a,2)->tag);
            for (unsigned off=0;off<1024;off++) {
                for (unsigned k=0;k<2;k++) {
                    uint32_t pa=0,va=(k ? b : a)+off;
                    uint32_t *p=mapped_word(va,1,&pa);
                    REQUIRE(pa==va && p==word(va,0) && m->tag==rpc_tag(va));
                }
            }
            rpc_write8(a+3,0x77);
            REQUIRE(rpc_read8(a+3)==0x77 && rpc_read32(a)==0x77440000u+j);
            REQUIRE(rpc_read32(b)==0x22550000u+j);
            REQUIRE(rpc_read32(c)==0x33660000u+j);
            REQUIRE(m->tag==rpc_tag(c) && alt->tag==rpc_tag(b));
            REQUIRE(rpc_read32(b)==0x22550000u+j);
        }
    }
    REQUIRE(rpc_probe.read_fill==6*RPC_GRANTS && rpc_probe.read_conflict==4*RPC_GRANTS);
    REQUIRE(rpc_probe.read_replace==2*RPC_GRANTS && rpc_probe.read_second==2*RPC_GRANTS*2051);
    REQUIRE(!rpc_probe.read_io);
    // A device access at every index may touch neither read grant.
    for (unsigned bank=0;bank<2;bank++) {
        mem_set_privilege(bank);
        for (unsigned j=0;j<RPC_GRANTS;j++) {
            unsigned dev=0x03000000u+1024*j,pa=0;
            struct mapping m=*rpc_entry(dev,1),v=*rpc_entry(dev,RPC_READ_WAY);
            REQUIRE(!mapped_word(dev,1,&pa) && pa==dev);
            REQUIRE(m.tag==rpc_entry(dev,1)->tag && v.tag==rpc_entry(dev,RPC_READ_WAY)->tag);
            REQUIRE((m.tag&3)==(2|bank) && (v.tag&3)==(2|bank));
        }
    }
    REQUIRE(rpc_probe.read_io==2*RPC_GRANTS);
}

static void page_tables(void)
{
    const unsigned a=0x01000000,b=a+0x41000,table=RAM+0x4000,page=RAM+2*MIB;
    main_ram[RAM>>20]=RAM|0xc02;
    main_ram[a>>20]=table|1;
    main_ram[(table-RAM)/4]=page|0xff2;
    main_ram[(table-RAM)/4+65]=(page+0x1000)|0xff2;
    *word(page,1)=7; *word(page+0x1000,1)=9;
    cp15_write(0xee020f10,RAM);
    cp15_write(0xee030f10,1);
    cp15_write(0xee010f10,0x127d);
    for (unsigned bank=0;bank<2;bank++) {
        mem_set_privilege(bank);
        REQUIRE(rpc_read32(a)==7 && rpc_read32(b)==9);
        REQUIRE(rpc_entry(a,RPC_READ_WAY)->tag==rpc_tag(a));
    }
    // A byte write revokes the first AP quarter for USER in both ways.
    rpc_write8(table,0xd2);
    for (unsigned bank=0;bank<2;bank++) {
        mem_set_privilege(bank);
        REQUIRE(!rpc_entry(a,1)->tag && !rpc_entry(a,RPC_READ_WAY)->tag);
        REQUIRE(physical(a,PEEK)==(bank ? page : UINT32_MAX));
        REQUIRE(physical(a+1024,PEEK)==page+1024);
    }
    REQUIRE(rpc_read32(a)==7 && rpc_read32(b)==9 && rpc_read32(a)==7);
    rpc_write32(table,(page+0x1000)|0xff2);
    REQUIRE(rpc_read32(a)==9 && rpc_read32(b)==9);
    rpc_write32(b,0x87654321);
    REQUIRE(rpc_read32(a)==0x87654321);
    cp15_write(0xee080f17,0);
    REQUIRE(!rpc_entry(a,1)->tag && !rpc_entry(a,RPC_READ_WAY)->tag);
}

int main(void)
{
    main_ram=calloc(1,128*MIB);
    image=calloc(1,ROM_WINDOW); video=calloc(1,2*MIB);
    if (!main_ram || !image || !video) fatal("Allocation failed\n");
    arm_init(); arm_reset(CPUModel_SA110); invalidate_mappings();
    rpc_probe.active=1;
    fill_sets();
    rpc_probe.active=0;
    page_tables();
    puts("PASS: 1048576 secondary byte offsets, both banks, devices, PA, aliases, TLB and AP changes");
    free(image); free(main_ram); free(video);
    return 0;
}
