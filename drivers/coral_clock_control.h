// SPDX-License-Identifier: MIT
// Optional Coral OSM control. The only writable register is the shared
// desired-state index. Voltage, clock sources, limits and LUTs stay in firmware.
#pragma once
#include "coral_osm.h"
#include "coral_thermal_guard.h"
#include "coral_skin.h"

#define CORAL_OSM_DCVS 0xbcu

struct coral_steps {
    uint32_t raw[CORAL_OSM_ROWS];
    uint8_t row[CORAL_OSM_ROWS];
    unsigned count, level, inherited;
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
            s->inherited=s->level;
            return true;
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

// Target calculation from the Pixel's schedutil governor. The XNU port
// supplies utilization from the busiest processor in each policy.
enum { CORAL_UP_US=500, CORAL_DOWN_US=20000, CORAL_UTIL_MAX=1024 };
static inline unsigned coral_utilization(uint64_t elapsed,uint64_t idle)
{
    if (idle>=elapsed || elapsed>UINT64_MAX/CORAL_UTIL_MAX) return 0;
    return (unsigned)((elapsed-idle)*CORAL_UTIL_MAX/elapsed);
}

struct coral_load_sample {
    uint64_t at,idle[8];
};

static inline void coral_busy_domains(const struct coral_load_sample *before,
        const struct coral_load_sample *now,unsigned isolated,unsigned util[3])
{
    for (unsigned i=0;i<3;i++) util[i]=0;
    if (!before->at || now->at<=before->at) return;
    for (unsigned cpu=0;cpu<8;cpu++) {
        unsigned g=cpu<4 ? 0 : cpu<7 ? 1 : 2;
        unsigned logical=7-cpu;
        if ((isolated&(1u<<cpu)) || now->idle[logical]<before->idle[logical]) continue;
        unsigned busy=coral_utilization(now->at-before->at,
                                       now->idle[logical]-before->idle[logical]);
        if (busy>util[g]) util[g]=busy;
    }
}

// Track each independent controller's HIGH/LOW crossings. The limit
// register can reflect the current request outside mitigation. Never
// interpret a cold, idle vote as a permanent maximum for that cluster.
static inline unsigned coral_lmh_active(unsigned previous,const int32_t tm0[16])
{
    unsigned flags=0;
    for (unsigned i=0;i<12;i++) {
        unsigned domain=i<4 ? 1 : 2;
        int t=tm0[i<4 ? i+1 : i+3];
        if (t>=CORAL_LMH_HIGH/100 || ((previous&domain) &&
            (t>CORAL_LMH_LOW/100 || t< -400))) flags|=domain;
    }
    return flags;
}

static inline unsigned coral_die_limit(unsigned domain,unsigned active,
        unsigned lmh_khz,unsigned pop_khz)
{
    unsigned cap=domain ? pop_khz : 0;
    if (active&(domain ? 2u : 1u)) {
        // An invalid register during mitigation cannot authorize a boost.
        // A valid full-rate vote is allowed during hardware recovery.
        if (!lmh_khz) return coral_rates[domain][0];
        if (!coral_lmh_recovered(domain!=0,lmh_khz) &&
            (!cap || lmh_khz<cap)) cap=lmh_khz;
    }
    return cap;
}

// The PoP cooling maps address CPU4..7. Their shared LMH controller
// receives the lowest nonzero vote. Level 0 means no additional ceiling.
static inline unsigned coral_pop_limit(const unsigned step[2])
{
    unsigned cap=0;
    for (unsigned i=0;i<2;i++) {
        unsigned top=i ? 19 : 16;
        if (step[i]>top) return UINT32_MAX;
        if (!step[i]) continue;
        unsigned khz=coral_rates[1+i][top-step[i]];
        if (!cap || khz<cap) cap=khz;
    }
    return cap;
}

// Only the worker owns the mailbox after initialization. The only
// post-startup request is the firmware's two-value thermal FCAP packet.
// Derive it from the two cooling states, never a caller-supplied rate.
static inline int coral_pop_vote(const struct coral_lmh_bus *bus,struct coral_lmh_page *page,
        uint64_t physical,const unsigned step[2],unsigned *applied)
{
    unsigned cap=coral_pop_limit(step);
    if (cap==UINT32_MAX || !coral_lmh_address(page,physical)) return -1;
    if (cap==*applied) return 0; // No release of an inherited vote at boot.
    page->value[0]=0x54484d4c;
    page->value[1]=0;
    page->value[2]=0x46434150;
    page->value[3]=2;
    page->value[4]=cap ? cap : UINT32_MAX;
    page->value[5]=cap!=0;
    page->extra[0]=0x6370312d;
    for (unsigned j=1;j<8;j++) page->extra[j]=0;
    bus->publish(page);
    uint64_t answer=0;
    int rc=bus->invoke(0x42001310,0x15,physical,6*sizeof(uint32_t),0x44435653,
                       physical+64,&answer);
    if (!rc) *applied=cap;
    return rc;
}

static inline unsigned coral_clock_ceiling(const struct coral_steps *s,unsigned domain,
                                           unsigned skin,unsigned limit)
{
    if (domain>=CORAL_OSM_GROUPS || !s->count || s->count>CORAL_OSM_ROWS) return 0;
    unsigned cap=coral_skin_cap(skin,domain);
    if (limit && (!cap || limit<cap)) cap=limit;
    unsigned row=s->count-1;
    while (cap && row && coral_rates[domain][row]>cap) --row;
    return row;
}

// The heat steps for the skin hold only the largest processor down, from 40 degrees on:
// 2131, 1805, 1402 MHz of 2842, while the three beside it still have 2419. Clock for clock
// it does more, its own cache is twice theirs: 0.48 instructions a clock against 0.39 for
// an app's drawing thread, 1.03 against 0.87 for the window server (run 262). So it is
// slower than they are only below five sixths of their clock.
static inline bool coral_prime_slow(unsigned big_ceiling,unsigned prime_ceiling)
{
    return 6*coral_rates[2][prime_ceiling]<5*coral_rates[1][big_ceiling];
}

// What Android's INTERACTION hint asks for while a finger is down and until
// the scroll it started ends, from this phone's powerhint.json: a floor for
// each policy and a boost of 30% of the room that is left. A policy's load is
// also read over a shorter time then. Android remembers what a thread needed
// when it last ran. Here a frame's work was half done before its 20 ms showed.
enum { CORAL_TOUCH_BOOST=30, CORAL_TOUCH_SAMPLES=8, CORAL_TOUCH_MS=250, CORAL_FLING_MS=3000, CORAL_FLING_GAP_MS=100 };
static const unsigned coral_touch_khz[3]={1113600,1286400,1286400};
static inline bool coral_touch_active(uint64_t now_ms,uint64_t touch_ms,uint64_t frame_ms)
{
    if (!touch_ms || now_ms<touch_ms) return false;
    uint64_t since=now_ms-touch_ms;
    return since<CORAL_TOUCH_MS ||
        (since<CORAL_FLING_MS && frame_ms && now_ms>=frame_ms && now_ms-frame_ms<CORAL_FLING_GAP_MS);
}
static inline unsigned coral_touch_util(unsigned util,unsigned recent)
{
    if (recent>util) util=recent;
    return util>=CORAL_UTIL_MAX ? CORAL_UTIL_MAX : util+(CORAL_UTIL_MAX-util)*CORAL_TOUCH_BOOST/100;
}

// Its LAUNCH hint: every policy at its top for up to five seconds while an app
// comes to the front, and RAM at 6881. Android takes the hint back when the
// app has drawn. Here it ends once no core was a quarter busy for 200 ms, one
// second in at the earliest. The caller still applies every heat limit.
enum { CORAL_APP_MS=5000, CORAL_APP_LEAST_MS=1000, CORAL_APP_QUIET_MS=200, CORAL_APP_BUSY=CORAL_UTIL_MAX/4 };
struct coral_app_boost { uint64_t asked,quiet; bool on; };
static inline bool coral_app_boosted(struct coral_app_boost *b,uint64_t now_ms,uint64_t asked_ms,unsigned busiest)
{
    if (asked_ms && asked_ms!=b->asked) *b=(struct coral_app_boost){asked_ms,now_ms,true};
    if (!b->on) return false;
    if (busiest>=CORAL_APP_BUSY) b->quiet=now_ms;
    uint64_t since=now_ms>b->asked ? now_ms-b->asked : 0;
    if (since>=CORAL_APP_MS || (since>=CORAL_APP_LEAST_MS && now_ms>=b->quiet+CORAL_APP_QUIET_MS)) b->on=false;
    return b->on;
}
// An app that comes to the front without a touch shortly before is iOS's own
// doing, such as a launch in advance, and no one waits for it.
enum { CORAL_APP_TOUCH_MS=1500 };
static inline bool coral_app_wanted(uint64_t now_ms,uint64_t touch_ms)
{
    return touch_ms && now_ms>=touch_ms && now_ms-touch_ms<CORAL_APP_TOUCH_MS;
}

static inline unsigned coral_clock_level(const struct coral_steps *s,unsigned g,
        unsigned util,unsigned ceiling,uint64_t elapsed_us,bool touched)
{
    if (g>=CORAL_OSM_GROUPS || s->count>CORAL_OSM_ROWS || ceiling>=s->count ||
        s->level>=s->count || util>CORAL_UTIL_MAX) return 0;
    unsigned top=coral_rates[g][s->count-1];
    unsigned freq=(unsigned)((uint64_t)(top+(top>>2))*util/CORAL_UTIL_MAX);
    // Active policy floors observed on TP1A.221005.002.B2. A thermal
    // ceiling always wins, including below a normal policy floor.
    if (!g && freq<576000) freq=576000;
    if (touched && freq<coral_touch_khz[g]) freq=coral_touch_khz[g];
    unsigned next=0;
    while (next<ceiling && coral_rates[g][next]<freq) ++next;
    if (s->level>ceiling) return next;
    if (next>s->level && elapsed_us<CORAL_UP_US) return s->level;
    if (next<s->level && elapsed_us<CORAL_DOWN_US) return s->level;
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
