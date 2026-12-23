// SPDX-License-Identifier: GPL-2.0-only
#ifndef RPC_STREAM_H
#define RPC_STREAM_H

#include <stdint.h>

// Observe completed serial SD0 snapshots at link polls after Wimp startup.
// The desktop can service silent DMA indefinitely, even at a high rate.
// A rise from a live low rate allows advance notice during silent loading.
// Otherwise require actual PCM output. Never depend on FIFO depth: it can
// fall to zero precisely when playback needs the most help.
struct rpc_stream_policy {
    uint32_t captured, audible, entry_polls, last_bank, last_signal;
    unsigned initialized, armed, streak, active;
};

// now is monotonic milliseconds modulo 2^32. Pass zero Hz for disabled
// or non-serial DMA. Both PCM counters are cumulative and may wrap.
static inline int rpc_stream_detect(struct rpc_stream_policy *p, uint32_t now,
                                    uint32_t polls, uint32_t hz,
                                    uint32_t captured, uint32_t audible)
{
    if (!p->initialized) {
        p->initialized=1;
        p->captured=captured;
        p->audible=audible;
        return 0;
    }
    unsigned fresh=captured!=p->captured;
    unsigned high=hz>=32000;
    if (!high) {
        p->streak=0;
        if (fresh && hz) p->armed=1;
    } else if (fresh) {
        unsigned sound=audible!=p->audible;
        if (sound) p->last_signal=now;
        if (!p->active) {
            // Count distinct observations, not the size of one jump
            // after a stall. Three normal 10 ms banks fit the prefill.
            if (now-p->last_bank>100) p->streak=0;
            if (!p->armed && !sound) p->streak=0;
            else if (++p->streak==3) {
                p->active=1;
                p->armed=p->streak=0;
                p->entry_polls=polls;
                p->last_signal=now;
            }
        }
        p->last_bank=now;
    }
    if (fresh || !high) p->audible=audible;
    p->captured=captured;
    if (p->active) {
        unsigned wimp=polls!=p->entry_polls;
        // A brief mute, underrun or DMA reset need not change policy.
        // A return to a low rate with Wimp activity is less ambiguous.
        // Also release if the desktop continues sending high-rate silence.
        if (now-p->last_bank>=1500 ||
            (wimp && hz && !high && now-p->last_bank>=250) ||
            (wimp && now-p->last_signal>=1500)) {
            p->active=0;
            if (high) p->armed=0;
        }
    }
    return p->active;
}

#endif
