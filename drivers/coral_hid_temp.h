// SPDX-License-Identifier: MIT
// Polled temperature device. See docs/relay.md for the IOHID event format
// and Google's assignment of physical TSENS inputs to the three CPU groups.
#pragma once
#include <stdint.h>
#include <stdbool.h>

enum {
    CORAL_PERF_AVG, CORAL_PERF_MAX, CORAL_PRIME_AVG, CORAL_PRIME_MAX,
    CORAL_EFF_AVG, CORAL_EFF_MAX, CORAL_CELL_TEMP, CORAL_TEMP_COUNT
};

// Zero-based TSENS0 input numbers. Two sensors per performance core,
// including the prime core. A partial group cannot yield a valid maximum.
static inline bool coral_cluster_celsius100(const int32_t tm0[16], unsigned channel, int *out)
{
    static const uint16_t inputs[]={0x3b80,0x4400,0x001e}; // 7..9 + 11..13, 10 + 14, 1..4
    if (channel>=CORAL_CELL_TEMP || !tm0 || !out) return false;
    unsigned mask=inputs[channel/2];
    int peak=-400, sum=0, count=0;
    for (unsigned i=0; i<16; ++i) {
        if (!(mask&(1u<<i))) continue;
        int t=tm0[i];
        if (t < -400 || t > 1500) return false;
        if (peak<t) peak=t;
        sum+=t;
        count++;
    }
    if (!count) return false;
    *out=(channel&1) ? peak*10 : sum*10/count;
    return true;
}

// A single event with no attributes and no children. Both timestamps
// and service IDs are native 64-bit values, temperature is signed 16.16.
struct __attribute__((packed,aligned(4))) coral_temp_event {
    uint64_t timestamp, sender;
    uint32_t options, attributes, count;
    uint32_t size, type, event_options, depth_and_reserved;
    int32_t level;
};

static inline bool coral_temp_encode(struct coral_temp_event *out, int celsius100,
                                     uint64_t sender, uint64_t time, uint64_t now, uint64_t ttl)
{
    if (!out || !sender || !time || !ttl || now<time || now-time>=ttl ||
        celsius100 < -4000 || celsius100>15000) return false;
    out->timestamp=time;
    out->sender=sender;
    out->options=out->attributes=out->event_options=out->depth_and_reserved=0;
    out->count=1;
    out->size=20;
    out->type=15;
    out->level=(int32_t)((int64_t)celsius100*65536/100);
    return true;
}
