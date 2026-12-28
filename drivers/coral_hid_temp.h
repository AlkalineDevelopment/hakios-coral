// SPDX-License-Identifier: MIT
// Polled temperature device. See docs/relay.md for the IOHID event format
// and Google's assignment of physical TSENS inputs to the three CPU groups.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "coral_domains.h"

enum {
    CORAL_PERF_AVG, CORAL_PERF_MAX, CORAL_PRIME_AVG, CORAL_PRIME_MAX,
    CORAL_EFF_AVG, CORAL_EFF_MAX, CORAL_CELL_TEMP,
    CORAL_GPU0_AVG, CORAL_GPU_MAX, CORAL_GPU1_AVG,
    CORAL_NPU_AVG, CORAL_NPU_MAX, CORAL_DOMAIN_FIRST,
    CORAL_TEMP_COUNT=CORAL_DOMAIN_FIRST+14
};

// Three independent masks, one bit per channel. Preserve the original
// seven bit positions when adding the GPU and neural processor probes.
enum { CORAL_TEMP_PUBLISHED=0, CORAL_TEMP_OPENED=16, CORAL_TEMP_COPIED=32 };
static inline uint64_t coral_temp_bit(unsigned channel, unsigned shift)
{
    if (channel>=CORAL_TEMP_COUNT || (shift!=CORAL_TEMP_PUBLISHED &&
        shift!=CORAL_TEMP_OPENED && shift!=CORAL_TEMP_COPIED)) return 0;
    return 1ULL<<((channel%16)+shift);
}

// Combine only measurements from the same poll. A single missing value
// invalidates the group. Each mask has a mean and a maximum product.
static inline bool coral_domain_celsius100(const int32_t tm0[16],const int32_t tm1[12],
                                           unsigned ch,int *out)
{
#define DOMAIN_BITS(key,name,bits) bits,
    static const uint32_t masks[]={CORAL_DOMAINS(DOMAIN_BITS)};
#undef DOMAIN_BITS
    if (!tm0 || !tm1 || !out || ch<CORAL_DOMAIN_FIRST || ch>=CORAL_TEMP_COUNT) return false;
    unsigned index=ch-CORAL_DOMAIN_FIRST;
    if (index/2>=sizeof(masks)/sizeof(masks[0])) return false;
    uint32_t bits=masks[index/2];
    int peak=-400, total=0, count=0;
    for (unsigned i=0;i<28;i++) {
        if (!(bits&(1u<<i))) continue;
        int t=i<16 ? tm0[i] : tm1[i-16];
        if (t < -400 || t>1500) return false;
        if (t>peak) peak=t;
        total+=t;
        ++count;
    }
    if (!count) return false;
    *out=(index&1) ? peak*10 : total*10/count;
    return true;
}

// The physical panel has no lowercase hex glyphs. Seventeen characters
// fit in the existing 640-pixel service field at a six-pixel scale.
static inline void coral_temp_label(char out[18], uint64_t activity)
{
    out[0]='H'; out[1]='X'; out[2]=' ';
    for (unsigned field=0; field<3; ++field) {
        for (unsigned n=0; n<4; ++n)
            out[3+field*5+n]="0123456789ABCDEF"[(activity>>(field*16+12-n*4))&15];
        out[7+field*5]=field<2 ? '/' : 0;
    }
}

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

// The SM8150 map has one probe in each of gpuss-0, gpuss-1 and npu.
// Advertise one GPU maximum across both zones only if both are valid.
// The NPU has a single probe, so its spatial average and maximum agree.
static inline bool coral_accel_celsius100(const int32_t tm0[16], const int32_t tm1[12],
                                          unsigned channel, int *out)
{
    if (!tm0 || !tm1 || !out) return false;
    int32_t t;
    switch (channel) {
    case CORAL_GPU0_AVG: t=tm0[15]; break;
    case CORAL_GPU_MAX:
        if (tm0[15] < -400 || tm0[15] > 1500 || tm1[11] < -400 || tm1[11] > 1500)
            return false;
        t=tm0[15]>tm1[11] ? tm0[15] : tm1[11];
        break;
    case CORAL_GPU1_AVG: t=tm1[11]; break;
    case CORAL_NPU_AVG: case CORAL_NPU_MAX: t=tm1[8]; break;
    default: return false;
    }
    if (t < -400 || t > 1500) return false;
    *out=t*10;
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
