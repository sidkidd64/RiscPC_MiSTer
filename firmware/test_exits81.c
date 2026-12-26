// SPDX-License-Identifier: GPL-2.0-only
#define main firmware_main
#include "icebird.c"
#undef main
#define REQUIRE(x) do { if (!(x)) fatal("Exit81 line %d: %s\n",__LINE__,#x); } while (0)
int main(void)
{
#ifdef RPC_V81
    static const unsigned reasons[]={1024,256,512,192,128+16384,128+2048,
                                     128+4096,128+8192,128,0};
    rpc_count79_begin(0);
    REQUIRE(!rpc_exitmask81);
    rpc_count79_end(0,0);
    rpc_profile79=rpc_profile80=1;
    rpc_count79_begin(2);
    for (unsigned i=0;i<EXIT_REASONS81;i++) rpc_record81(reasons[i]|3,i,0x5678);
    for (unsigned i=0;i<EXIT_REASONS81;i++) REQUIRE(rpc_exits81.count[i]==1);
    REQUIRE(rpc_exits81.tiny==5 && rpc_exits81.empty==1);
    rpc_count79_begin(1);
    REQUIRE(rpc_exitmask81==6);
    for (unsigned i=0;i<32768;i++) rpc_record81(128,2,0x1234);
    REQUIRE(rpc_spans81[1].samples>100 && rpc_spans81[1].samples<400);
    unsigned saved=rpc_spans81[1].samples;
    rpc_count79_end(1,1);
    REQUIRE(rpc_exitmask81==4);
    for (unsigned i=0;i<65536;i++) rpc_record81(1024,10,0x5678);
    REQUIRE(rpc_spans81[1].samples==saved && rpc_spans81[2].samples>saved);
    REQUIRE(rpc_exits81.count[EXIT_SHORT81]==65537 && rpc_exits81.count[EXIT_GUARD81]==32769);
    rpc_count79_end(2,1);
    REQUIRE(!rpc_exitmask81);
    puts("PASS: ten return causes, overlapping scene and stream, opt-out and sampling");
#else
    puts("No v81 backend");
#endif
    return 0;
}
