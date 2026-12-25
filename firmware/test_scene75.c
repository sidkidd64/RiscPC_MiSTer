// SPDX-License-Identifier: GPL-2.0-only
// One boot sound before a high-rate stream, a silent preload and a
// returning desktop. Phase splits must not invent or lose an ACK.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>

int main(void)
{
    struct rpc_scene75 s={0};
    struct hdmi_port p={0};
    uint64_t base=UINT32_MAX-20ull;
    rpc_scene75_update(&p,&s,base,400,0);
    p.delta=HDMI_FIRST;
    hdmi_motion_ack(&p,base);
    rpc_scene75_update(&p,&s,base+10,400,1);
    assert(s.active && !s.signal && !p.motion.first);
    p.delta=HDMI_REPEAT;
    hdmi_motion_ack(&p,base+17);
    rpc_scene75_update(&p,&s,base+20,400,1);
    assert(!s.signal && p.motion.ms==17 && p.motion.repeat==1);
    rpc_scene75_update(&p,&s,base+30,401,1);
    assert(s.first==base+30 && s.signal && !p.motion.ms);
    p.delta=HDMI_CHANGED;
    hdmi_motion_ack(&p,base+34);
    assert(p.motion.ms==17 && p.motion.changed==1 && p.motion.peak_ms==34);
    rpc_scene75_update(&p,&s,base+35,405,1);
    rpc_motion75_report(&p,&s);
    assert(!p.motion.changed && p.motion_ack_ms==base+34);
    rpc_scene75_update(&p,&s,base+50,405,1);
    p.delta=HDMI_REPEAT;
    hdmi_motion_ack(&p,base+52);
    rpc_scene75_update(&p,&s,base+55,408,1);
    assert(s.last==base+55 && s.first==base+30 && p.motion.ms==18);
    rpc_scene75_update(&p,&s,base+60,408,0);
    assert(!s.active && !p.motion.ms);
    rpc_scene75_update(&p,&s,base+64,408,1);
    rpc_scene75_update(&p,&s,base+100,408,0);
    assert(!s.active && !s.signal && !s.first && !s.last);
    puts("PASS: ACK time, stream boundaries, silent lead, wrap and nonzero PCM span");
    return 0;
}
