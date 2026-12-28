// SPDX-License-Identifier: MIT
// Read-only SM8150 clock observations. See the Pixel kernel's
// drivers/clk/qcom/clk-cpu-osm.c. No votes, control writes or PMU setup.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define CORAL_OSM_FIRST 0x18323000u
#define CORAL_OSM_SPAN 0x5200u
#define CORAL_OSM_GROUPS 3u
#define CORAL_OSM_STRIDE 0x20u
#define CORAL_OSM_LUT 0x110u
#define CORAL_OSM_ROWS 40u
#define CORAL_OSM_REQUEST 0x920u
#define CORAL_OSM_CYCLES 0x9c0u

struct coral_osm_sample {
    uint64_t when;
    uint32_t cycles;
    unsigned peak;
};

static inline bool coral_osm_enabled(const volatile uint32_t *base)
{
    if (!base) return false;
    uint32_t value=base[0];
    return value!=0xffffffffu && (value&1);
}

static inline unsigned coral_osm_khz(uint32_t row)
{
    if (row==UINT32_MAX) return 0;
    // Alternate source at 300 MHz, or a multiple of the 19.2 MHz XO.
    unsigned khz=row>>30 ? (row&255u)*19200u : 300000u;
    return khz<=3000000 ? khz : 0;
}

static inline unsigned coral_osm_requested(const volatile uint32_t *base)
{
    if (!coral_osm_enabled(base)) return 0;
    unsigned index=base[CORAL_OSM_REQUEST/4];
    if (index>=CORAL_OSM_ROWS) return 0;
    uint32_t row=base[(CORAL_OSM_LUT+index*CORAL_OSM_STRIDE)/4];
    return (coral_osm_khz(row)+500)/1000;
}

// Entry zero is the shared counter or the first CPU when a group can
// request per-core states. This is a wall-time rate, including idle time.
// Drop long intervals which could hide a second wrap at the maximum rate.
static inline unsigned coral_osm_rate(struct coral_osm_sample *s,uint32_t cycles,uint64_t now_ns)
{
    uint64_t before=s->when;
    uint32_t delta=cycles-s->cycles;
    s->cycles=cycles;
    s->when=now_ns;
    if (!before || now_ns<=before) return 0;
    uint64_t interval=now_ns-before;
    if (interval<100000000 || interval>1300000000 || !delta) return 0;
    unsigned mhz=(unsigned)(((uint64_t)delta*1000+interval/2)/interval);
    if (mhz>3000) return 0;
    if (mhz>s->peak) s->peak=mhz;
    return mhz;
}

static inline const volatile uint32_t *coral_osm_group(const volatile uint32_t *base, unsigned g)
{
    const unsigned offsets[]={0,0x2800,0x4800};
    _Static_assert(0x4800+CORAL_OSM_CYCLES+4<=CORAL_OSM_SPAN,"counter in mapping");
    return base && g<CORAL_OSM_GROUPS ? base+offsets[g]/4 : (const volatile uint32_t *)0;
}
