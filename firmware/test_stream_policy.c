// SPDX-License-Identifier: GPL-2.0-only
// Build standalone, or link into the same firmware test harness as test_sd0.
#ifdef ICEBIRD_HDMI
#define main firmware_main
#include "icebird.c"
#undef main
#endif
#include "rpc_stream.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr,"SD0 stream policy failed at line %d\n",__LINE__); \
    exit(1); } } while (0)

struct sequence {
    struct rpc_stream_policy policy;
    uint32_t now, polls, banks, audible;
    unsigned edges, state;
};

static void observe(struct sequence *s, unsigned ms, unsigned hz,
                    unsigned banks, unsigned audible)
{
    s->now+=ms;
    s->banks+=banks;
    s->audible+=audible;
    unsigned next=rpc_stream_detect(&s->policy,s->now,s->polls,hz,s->banks,s->audible);
    s->edges+=next!=s->state;
    s->state=next;
}

static void run_banks(struct sequence *s, unsigned n, unsigned hz, unsigned audible)
{
    while (n--) {
        for (unsigned i=1;i<10;++i) observe(s,1,hz,0,0);
        observe(s,1,hz,1,audible);
    }
}

static void check_loading(void)
{
    struct sequence s={0};
    observe(&s,1,41666,900,1234); // counters inherited from boot
    run_banks(&s,500,20833,0);
    run_banks(&s,500,17857,440);
    run_banks(&s,500,20833,0);
    CHECK(!s.edges);
    run_banks(&s,2,41666,0);
    CHECK(!s.state);
    run_banks(&s,1,41666,0);
    CHECK(s.state);
    run_banks(&s,4000,41666,0); // silent loading
    run_banks(&s,1000,41666,439);
    observe(&s,1499,0,0,0);
    observe(&s,1,41666,1,439);
    run_banks(&s,100,41666,439);
    CHECK(s.state && s.edges==1);
    ++s.polls;
    run_banks(&s,24,20833,0);
    CHECK(s.state);
    run_banks(&s,1,20833,0);
    CHECK(!s.state && s.edges==2);
    run_banks(&s,3,48000,0);
    CHECK(s.state && s.edges==3);
    observe(&s,1499,48000,0,0);
    CHECK(s.state);
    observe(&s,1,48000,0,0);
    CHECK(!s.state && s.edges==4);
}

static void check_silent_desktop(void)
{
    struct sequence s={0};
    run_banks(&s,500,44100,0);
    run_banks(&s,2,44100,400);
    run_banks(&s,500,44100,0);
    CHECK(!s.edges);
    // Output can arrive between bank observations.
    for (unsigned i=0;i<3;++i) {
        observe(&s,5,44100,0,40);
        observe(&s,5,44100,1,0);
    }
    CHECK(s.state);
    ++s.polls;
    run_banks(&s,400,44100,400);
    run_banks(&s,149,44100,0);
    CHECK(s.state && s.edges==1);
    run_banks(&s,500,44100,0);
    CHECK(!s.state && s.edges==2);
    run_banks(&s,3,44100,400);
    CHECK(s.state && s.edges==3);
}

static void check_boundaries(void)
{
    struct sequence s={.polls=UINT32_MAX};
    observe(&s,0,0,0,0);
    observe(&s,1,31999,1,5);
    observe(&s,1,32000,30,0);
    observe(&s,99,32000,0,0);
    observe(&s,2,32000,1,0); // prior bank too old
    observe(&s,100,32000,1,0);
    CHECK(!s.state);
    observe(&s,1,0,1,0);     // disabled or invalid serial
    observe(&s,1,32000,1,0);
    observe(&s,1,32000,1,0);
    CHECK(!s.state);
    observe(&s,1,32000,1,0);
    CHECK(s.state);
    ++s.polls;
    observe(&s,249,31999,1,0);
    CHECK(s.state);
    observe(&s,1,31999,1,0);
    CHECK(!s.state);
    // Counter and millisecond wrap do not invent or lose a transition.
    s=(struct sequence){.now=UINT32_MAX-40,.banks=UINT32_MAX-1,.audible=UINT32_MAX};
    observe(&s,0,48000,0,0);
    run_banks(&s,3,48000,1);
    CHECK(s.state && s.edges==1);
    observe(&s,1499,0,0,0);
    CHECK(s.state);
    observe(&s,1,0,0,0);
    CHECK(!s.state && s.edges==2);
}

int main(void)
{
    check_loading();
    check_silent_desktop();
    check_boundaries();
    puts("PASS: serial DMA rate, silent startup, active Wimp, stalls, return and wrap");
    return 0;
}
