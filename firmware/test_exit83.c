// SPDX-License-Identifier: GPL-2.0-only
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(x) do { if (!(x)) fatal("Exit83 line %d: %s\n",__LINE__,#x); } while (0)

#ifdef RPC_V83
static void sampled83(unsigned reason,unsigned left,uint32_t pc)
{
    rpc_rng81=136; // first thinning draw passes
    rpc_record83(reason,200-left,pc,left);
}
#endif

int main(void)
{
#ifdef RPC_V83
    rpc_count79_begin(0);
    REQUIRE(!rpc_exitmask81);
    rpc_count79_end(0,0);
    rpc_profile79=rpc_profile80=1;
    rpc_count79_begin(0);
    for (unsigned left=0;left<=180;left++) {
        for (unsigned n=4;n<=19;n++)
            rpc_record83(1024|n,200-left,0x1000,left);
        rpc_record83(192|6,200-left,0x1000,left);
        rpc_record83(256|4,200-left,0x1000,left);
    }
    struct rpc_budget83 *b=&rpc_exits81.budget;
    REQUIRE(!b->missing && b->tail[0]==16 && b->tail[1]==16 &&
            b->tail[2]==32 && b->tail[3]==177*16);
    REQUIRE(b->four[0]==1 && b->four[1]==1 && b->four[2]==1 &&
            b->four[3]==1 && b->four[4]==177 && b->five_seven==181*3);
    REQUIRE(b->planned[0]==1 && b->planned[1]==1 && b->planned[2]==179);
    rpc_count79_end(0,1);

    // Two addresses map to the same vote bucket. A rejected observation
    // cannot add its handoff to the incumbent's sample.
    unsigned alt=4;
    while ((((alt>>2)*2654435761u)>>23)!=0) alt+=4;
    rpc_batch.vector83=~0u;
    rpc_batch.resume83=17;
    rpc_batch.status83=1;
    rpc_count79_begin(2);
    sampled83(1028,0,0);
    sampled83(1028,1,0);
    ++rpc_batch.vector83;
    rpc_batch.resume83+=3;
    rpc_batch.status83+=5;
    rpc_count79_begin(1);
    REQUIRE(rpc_spans81[1].vector83==0 && rpc_spans81[1].resume83==20 &&
            rpc_spans81[1].status83==6);
    rpc_batch.vector83+=2;
    rpc_batch.resume83+=4;
    rpc_batch.status83+=6;
    REQUIRE(rpc_batch.vector83-rpc_spans81[2].vector83==3 &&
            rpc_batch.resume83-rpc_spans81[2].resume83==7 &&
            rpc_batch.status83-rpc_spans81[2].status83==11);
    sampled83(192|1,3,alt);
    REQUIRE(rpc_spans81[2].slot[0].n==1 && rpc_hot83[2][0].hits==2);
    REQUIRE(!rpc_hot83[2][0].planned && rpc_hot83[2][0].four==2 &&
            rpc_hot83[2][0].four_spare==1);
    REQUIRE(rpc_hot83[1][0].planned==1 && rpc_hot83[1][0].hits==1);
    rpc_count79_end(1,1);
    sampled83(128,4,alt);
    sampled83(128,4,alt);
    sampled83(256,0,alt);
    REQUIRE(rpc_spans81[2].slot[0].pc==alt && rpc_spans81[2].slot[0].n==2);
    REQUIRE(rpc_hot83[2][0].hits==2 && !rpc_hot83[2][0].partial &&
            !rpc_hot83[2][0].planned && rpc_hot83[2][0].guard==1);
    REQUIRE(rpc_hot83[2][0].tail[0]==1 && rpc_hot83[2][0].tail[3]==1);
    REQUIRE(rpc_hot83[1][0].hits==1);
    rpc_count79_end(2,1);
    rpc_count79_begin(0);
    sampled83(1029,2,0);
    REQUIRE(rpc_hot83[0][0].hits==1 && !rpc_hot83[0][0].four);
    rpc_count79_end(0,1);
    REQUIRE(!rpc_exitmask81);
    puts("PASS: remaining budgets, four-instruction tails, PC collisions and independent scopes");
#else
    puts("No v83 backend");
#endif
    return 0;
}
