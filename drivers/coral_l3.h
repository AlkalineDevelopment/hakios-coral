// SPDX-License-Identifier: MIT
// The cache that all eight processors share has a clock of its own, the first of
// the four controllers of qcom,cpucc. Until run 250 it stayed for good at what the
// bootloader had left, 1536 MHz: fast enough (31.2 ns a line, 30.7 at the top 1613,
// run 251), but at rest too. Its registers are laid out as the processors' (coral_osm.h).
// Which speed belongs to which processor speed is Google's, from the core-dev-table
// of qcom,cpu0/4/7-cpu-l3-latmon in this phone's device tree. Android also counts
// cache misses, and leaves the cache slow while there are few. Here a group of
// processors that does nothing has no vote, and while something moves or an app
// starts the cache has no less than it had. Google asks for 1440 at an app's start.
// Voltages stay in firmware.
#pragma once
#include "coral_osm.h"

#define CORAL_L3_FIRST 0x18321000u
#define CORAL_L3_SPAN 0x1400u
enum { CORAL_L3_IDLE=51,        // Of 1024: a group under 5% busy has no vote
       CORAL_L3_MOVING=1536,
       CORAL_L3_DOWN_US=20000 };

struct coral_l3 {
    volatile uint32_t *base;
    uint32_t khz[CORAL_OSM_ROWS];
    unsigned count,level;
    uint64_t raised;            // When it was last asked for as much as it has, us
};

// kHz of a processor group, and the cache's MHz up to there.
static const struct { uint32_t cpu; uint16_t l3; } coral_l3_map[CORAL_OSM_GROUPS][14]={
    {{300000,300},{499200,403},{576000,499},{672000,614},{768000,710},{940800,806},{1036800,902},{1113600,998},
     {1209600,1075},{1305600,1171},{1382400,1267},{1478400,1344},{1632000,1536},{1785600,1613}},
    {{300000,300},{825600,614},{1171200,806},{1401600,998},{1708800,1267},{2016000,1344},{2227200,1536},{2419200,1613}},
    {{300000,300},{825600,614},{1171200,806},{1401600,998},{1708800,1267},{2016000,1344},{2419200,1536},{2841600,1613}}
};
static inline unsigned coral_l3_for(unsigned g,unsigned khz)
{
    unsigned mhz=0;
    if (g>=CORAL_OSM_GROUPS) return 0;
    for (unsigned i=0;i<14 && coral_l3_map[g][i].cpu;i++) {
        mhz=coral_l3_map[g][i].l3;
        if (khz<=coral_l3_map[g][i].cpu) break;
    }
    return mhz;
}

static inline unsigned coral_l3_floor(unsigned mhz,bool moving)
{
    return moving && mhz<CORAL_L3_MOVING ? CORAL_L3_MOVING : mhz;
}

// The table is the firmware's. One that does not look like this chip's leaves the
// cache as it is: 300 MHz first, rising, about 1.6 GHz last, repeated at its end.
static inline bool coral_l3_init(struct coral_l3 *c,volatile uint32_t *base)
{
    *c=(struct coral_l3){0};
    if (!coral_osm_enabled(base)) return false;
    unsigned at=base[CORAL_OSM_REQUEST/4],n=0;
    for (;n<CORAL_OSM_ROWS;n++) {
        unsigned khz=coral_osm_khz(base[(CORAL_OSM_LUT+n*CORAL_OSM_STRIDE)/4]);
        if (!khz || (n && khz<c->khz[n-1])) return false;
        if (n && khz==c->khz[n-1]) break;
        c->khz[n]=khz;
    }
    if (n<8 || n==CORAL_OSM_ROWS || c->khz[0]!=300000 || c->khz[n-1]<1500000 || c->khz[n-1]>1700000 || at>=n) return false;
    c->base=base;
    c->count=n;
    c->level=at;
    return true;
}

static inline unsigned coral_l3_level(const struct coral_l3 *c,unsigned mhz)
{
    unsigned i=0;
    // (The device tree rounds two of its speeds by up to 0.8 MHz.)
    while (i+1<c->count && c->khz[i]+1000<mhz*1000) ++i;
    return i;
}

// Up at once, down after 20 ms without need, as the processors. Nothing else may
// write this request: another value there ends our part, and the cache keeps it.
static inline bool coral_l3_vote(struct coral_l3 *c,unsigned mhz,uint64_t now_us)
{
    if (!c->base) return false;
    unsigned level=coral_l3_level(c,mhz);
    if (level>=c->level) c->raised=now_us;
    else if (now_us-c->raised<CORAL_L3_DOWN_US) return true;
    if (level==c->level) return true;
    if (!coral_osm_enabled(c->base) || c->base[CORAL_OSM_REQUEST/4]!=c->level) { c->base=0; return false; }
    c->base[CORAL_OSM_REQUEST/4]=level;
#if defined(__aarch64__)
    __asm__ volatile("dsb sy" ::: "memory");
#endif
    c->level=level;
    return true;
}
static inline unsigned coral_l3_mhz(const struct coral_l3 *c)
{
    return c->base ? (c->khz[c->level]+500)/1000 : 0;
}

// How long one line of 1 MiB takes that is in this cache and in no core's own: each
// line names the next, in an order that no prefetcher follows.
enum { CORAL_L3_LINES=16384 };
static inline unsigned coral_l3_next(unsigned line) { return (line*4005+3301)%CORAL_L3_LINES; }
static inline void coral_l3_chain(uint32_t *lines)
{
    for (unsigned i=0;i<CORAL_L3_LINES;i++) lines[i*16]=coral_l3_next(i);
}
static inline unsigned coral_l3_walk(const volatile uint32_t *lines,unsigned at,unsigned n)
{
    while (n--) at=lines[at*16];
    return at;
}
