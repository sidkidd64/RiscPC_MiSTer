// SPDX-License-Identifier: GPL-2.0-only
// Synthetic classic heaps behind the production MMU. No ROM required.
#define main firmware_main
#include "icebird.c"
#undef main
#include "rpc_rma.h"
#define CHECK(x) do { if (!(x)) fatal("RMA check %d: %s\n", __LINE__, #x); } while (0)

static void check_heap(const char *status, unsigned size, unsigned total,
                       unsigned largest, unsigned holes, unsigned tail)
{
    uint32_t saved[7];
    memcpy(saved,sysreg,sizeof saved);
    int priv=memmode;
    struct rpc_rma_info info={1,2,3,4,5,NULL};
    CHECK(rpc_rma_measure(&info)==(!strcmp(status,"ok")));
    CHECK(info.status && !strcmp(info.status,status));
    CHECK(info.size==size && info.free_bytes==total && info.largest==largest);
    CHECK(info.holes==holes && info.tail==tail);
    CHECK(memmode==priv && !memcmp(saved,sysreg,sizeof saved));
    CHECK(!io_count && !arm.event && !steps && !table_used[0] && !table_used[16]);
    CHECK(!translations[0] && !translations[1] && !translations[2]);
}
#define REJECT(why) check_heap(why,0,0,0,0,0)

int main(void)
{
    main_ram=calloc(1,12*MIB);
    CHECK(main_ram);
    uint32_t *l1=main_ram+33, *l2=main_ram+0x4000/4;
    uint32_t *h=main_ram+MIB/4, *next=main_ram+3*MIB/4;
    sysreg[2]=RAM; sysreg[3]=1;
    sysreg[5]=7; sysreg[6]=0x840a30;
    REJECT("mmu");
    mmu=1;
    REJECT("unmapped");
    *l1=(RAM+0x4000)|1;
    l2[0]=(RAM+MIB)|0xaa2; // read-only user mapping
    REJECT("signature");
    h[0]=0x70616548; h[2]=16; h[3]=4096;
    check_heap("ok",4096,4080,4076,0,4080);
    h[2]=4096;
    check_heap("ok",4096,0,0,0,0);
    h[2]=4097;
    REJECT("bounds");
    h[2]=8;
    REJECT("bounds");
    h[2]=32; h[3]=11*MIB+8;
    REJECT("bounds");
    h[3]=8192;
    REJECT("unmapped");
    l2[1]=(RAM+3*MIB)|0xaa2;
    h[1]=12; h[2]=8176; h[4]=4096-16; h[5]=120;
    next[0]=1024; next[1]=96;
    next[256]=0; next[257]=48;
    check_heap("ok",8192,280,116,3,16);
    l2[1]=(RAM+3*MIB)|0xa62; // second quarter privileged only
    REJECT("unmapped");
    memmode=1;
    check_heap("ok",8192,280,116,3,16);
    memmode=0;
    l2[1]=0x03200ff2; // IOMD
    REJECT("unmapped");
    l2[1]=VRAM|0xff2;
    REJECT("unmapped");
    l2[1]=(RAM+3*MIB)|0xaa2;
    for (unsigned i=0;i<5;i++) {
        h[1]=((uint32_t[]){4,13,8172,8188,0xfffffffcu})[i];
        REJECT("link");
    }
    h[1]=12;
    next[0]=0xfffff010; // would wrap to the first node
    REJECT("link");
    next[0]=8; // inside the preceding block
    REJECT("link");
    next[0]=1024;
    for (unsigned i=0;i<4;i++) {
        next[257]=((uint32_t[]){0,12,3072,0xfffffff8u})[i];
        REJECT("block");
    }
    // Independent layouts: alternate used space and free spans, with
    // different gaps and enough holes to visit several 4 KiB pages.
    *l1=(RAM+MIB)|0xc02;
    for (unsigned trial=0;trial<512;trial++) {
        h[1]=0;
        uint32_t prev=4,pos=16,total=0,max=0,n=trial%97;
        for (unsigned i=0;i<n;i++) {
            unsigned used=8*(1+(i*31+trial*7)%89);
            h[pos/4]=used;
            pos+=used;
            unsigned span=8*(1+(i*59+trial*11)%71);
            h[prev/4]=pos-prev;
            h[pos/4]=0; h[pos/4+1]=span;
            prev=pos;
            total+=span;
            if (max<span) max=span;
            pos+=span;
        }
        h[pos/4]=16; pos+=16;
        h[2]=pos; h[3]=(pos+4095)&~4095u;
        unsigned tail=h[3]-pos;
        if (max<tail) max=tail;
        check_heap("ok",h[3],total+tail,max-4,n,tail);
    }
    h[2]=h[3]=131072; h[1]=12;
    for (unsigned i=0;i<4097;i++) {
        h[4+4*i]=16; h[5+4*i]=8;
    }
    h[4+4*4095]=0;
    check_heap("ok",131072,32768,4,4096,0);
    h[4+4*4095]=16;
    REJECT("limit");
    free(main_ram);
    puts("PASS: RMA, 512 fragmented heaps, user and privileged mappings, corrupt links and bounds");
    return 0;
}
