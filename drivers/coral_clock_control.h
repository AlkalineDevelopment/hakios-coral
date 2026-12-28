// SPDX-License-Identifier: MIT
// Optional Coral OSM control. The only writable register is the shared
// desired-state index. Voltage, clock sources, limits and LUTs stay in firmware.
#pragma once
#include "coral_osm.h"
#include "coral_thermal_guard.h"
#include "coral_skin.h"
#include "thermal_core.h"

#define CORAL_OSM_DCVS 0xbcu

struct coral_steps {
    uint32_t raw[CORAL_OSM_ROWS];
    uint8_t row[CORAL_OSM_ROWS];
    unsigned count, level, half;
};

// Stock coral TP1A.221005.002.B2 scaling_available_frequencies in kHz.
// The device reported empty scaling_boost_frequencies for all policies.
static const unsigned coral_rates[CORAL_OSM_GROUPS][CORAL_OSM_ROWS]={
    {300000,403200,499200,576000,672000,768000,844800,940800,1036800,
     1113600,1209600,1305600,1382400,1478400,1555200,1632000,1708800,1785600},
    {710400,825600,940800,1056000,1171200,1286400,1401600,1497600,1612800,
     1708800,1804800,1920000,2016000,2131200,2227200,2323200,2419200},
    {825600,940800,1056000,1171200,1286400,1401600,1497600,1612800,1708800,1804800,
     1920000,2016000,2131200,2227200,2323200,2419200,2534400,2649600,2745600,2841600}
};

// Match Google's clk-cpu-osm.c. Reject per-core DCVS, skip single-core
// boost entries and stop at the first repeated frequency. Require the
// inherited states and bounds observed on this Pixel under Android and XNU.
static inline bool coral_steps_init(struct coral_steps *s,const volatile uint32_t *base,unsigned g)
{
    static const unsigned inherited[]={1632000,710400,825600};
    if (g>=CORAL_OSM_GROUPS || !coral_osm_enabled(base) ||
        (g<2 && (base[CORAL_OSM_DCVS/4]&1))) return false;
    unsigned initial=base[CORAL_OSM_REQUEST/4], prior=0;
    if (initial>=CORAL_OSM_ROWS) return false;
    s->count=0;
    s->level=CORAL_OSM_ROWS;
    for (unsigned r=0;r<CORAL_OSM_ROWS;++r) {
        uint32_t raw=base[(CORAL_OSM_LUT+r*CORAL_OSM_STRIDE)/4];
        unsigned khz=coral_osm_khz(raw);
        if (!khz || khz<prior) return false;
        if (khz==prior) {
            if (s->count<2 || coral_rates[g][s->count] || s->level>=s->count || s->row[0]) return false;
            unsigned limit=coral_rates[g][s->count-1]/2;
            s->half=0;
            while (s->half+1<s->count && coral_rates[g][s->half+1]<=limit) ++s->half;
            return s->half>0;
        }
        prior=khz;
        if (((raw>>16)&7)==1) continue;
        if (khz!=coral_rates[g][s->count]) return false;
        if (r==initial && khz==inherited[g]) s->level=s->count;
        s->row[s->count]=(uint8_t)r;
        s->raw[s->count++]=raw;
    }
    return false;
}

// HakiOS thermal_core.h supplies the same one-row hysteresis as thermal=2.
// Use the more restrictive of the two measurements. The independent hard
// stop is 80 C die / 42 C cell. All inputs here are tenths of a degree.
static inline unsigned coral_clock_level(const struct coral_steps *s,int hot,int cell,bool fresh)
{
    static const struct th_policy die={.clear=600,.trip=650,.critical=760};
    static const struct th_policy battery={.clear=CORAL_CELL_CLEAR,.trip=CORAL_CELL_STEP,
                                           .critical=CORAL_CELL_MIN};
    if (!fresh || hot<0 || cell<0 || !s->count || s->level>=s->count) return 0;
    unsigned top=s->count-1, step=top-s->level;
    unsigned a=th_row(top,0,th_next_step(step,top,hot,&die));
    unsigned b=th_row(top,0,th_next_step(step,top,cell,&battery));
    // Step down toward half speed from 65 C, cap immediately at 72 C.
    // Never accelerate a slower domain when hot. Battery limits and
    // the minimum-speed fallback at 76 C can always request less.
    if (hot>=die.trip && hot<die.critical) {
        unsigned cap=s->level<s->half ? s->level : s->half;
        if (hot>=720 || a<cap) a=cap;
    }
    return a<b ? a : b;
}

static inline unsigned coral_native_level(const struct coral_steps *s,unsigned domain,
                                         unsigned skin,bool valid)
{
    if (!valid || domain>=3 || !s->count || s->count>CORAL_OSM_ROWS ||
        s->level>=s->count) return 0;
    unsigned cap=coral_skin_cap(skin,domain);
    // Preserve the gradual one-row ramp on recovery and on initial boot.
    // A new lower ceiling takes effect on this sample.
    unsigned next=s->level+(s->level+1<s->count);
    while (cap && next && coral_rates[domain][next]>cap) --next;
    return next;
}

// Recheck the hardware and both states before voting. A changed owner or
// malformed table must never turn into a write to an unknown row.
static inline bool coral_clock_vote(struct coral_steps *s,volatile uint32_t *base,
                                    unsigned g,unsigned level)
{
    if (g>=CORAL_OSM_GROUPS || !coral_osm_enabled(base) ||
        (g<2 && (base[CORAL_OSM_DCVS/4]&1)) ||
        s->count>CORAL_OSM_ROWS || level>=s->count || s->level>=s->count) return false;
    unsigned prior=s->row[s->level], row=s->row[level];
    if (prior>=CORAL_OSM_ROWS || row>=CORAL_OSM_ROWS ||
        coral_osm_khz(s->raw[level])!=coral_rates[g][level] ||
        base[CORAL_OSM_REQUEST/4]!=prior ||
        base[(CORAL_OSM_LUT+prior*CORAL_OSM_STRIDE)/4]!=s->raw[s->level] ||
        base[(CORAL_OSM_LUT+row*CORAL_OSM_STRIDE)/4]!=s->raw[level]) return false;
    if (level==s->level) return true;
    base[CORAL_OSM_REQUEST/4]=row;
#if defined(__aarch64__)
    __asm__ volatile("dsb sy" ::: "memory");
#endif
    if (!coral_osm_enabled(base) || base[CORAL_OSM_REQUEST/4]!=row) return false;
    s->level=level;
    return true;
}
