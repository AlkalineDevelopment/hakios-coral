// SPDX-License-Identifier: MIT
// Coral's thermal zones use physical CPU indices. The loader starts on
// CPU7, so XNU logical IDs run in the other direction.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "coral_tsens.h"
#include "coral_lmh.h"

// TSENS values are in tenths, the fuel gauge in hundredths, skin in mC.
enum {
    CORAL_HAL_SEVERE=950, CORAL_HAL_SHUTDOWN=1250,
    CORAL_CPU_ISOLATE=1100, CORAL_CPU_CLEAR=1000, CORAL_POP_TRIP=950,
    CORAL_CELL_SHUTDOWN=6000, CORAL_SKIN_SHUTDOWN=56000
};

struct coral_die {
    unsigned tripped;        // Independent hysteresis per TSENS input
    unsigned isolated;       // Physical CPU mask
    unsigned severe;         // HAL CPU mask, informational
    unsigned hot_domains;    // Affected LMH controllers
    bool shutdown;
};

static inline unsigned coral_logical_mask(unsigned physical)
{
    unsigned logical=0;
    for (unsigned i=0;i<8;i++)
        if (physical&(1u<<i)) logical|=1u<<(7-i);
    return logical;
}

// sched_isolate_cpu rejects an attempt to remove the last available CPU.
// Preserve that CPU across polls. Resolve simultaneous trips in CPU order.
static inline unsigned coral_isolate(unsigned prior,unsigned requested)
{
    if (requested!=255) return requested;
    unsigned available=(~prior)&255;
    for (unsigned i=8;i;i--)
        if (available&(1u<<(i-1))) return requested^(1u<<(i-1));
    return 127;
}

// cpu-0-[0..3]-step and cpu-1-[0..7]-step. Each cooling map has
// THERMAL_MAX_LIMIT as *both* bounds, i.e. scheduler isolation. The
// second sensor on a big CPU must clear independently of the first.
static inline struct coral_die coral_die_update(unsigned prior,const int32_t tm0[16],int gpu1)
{
    struct coral_die d={0};
    for (unsigned i=0;i<12;i++) {
        unsigned ch=i<4 ? i+1 : i+3;
        unsigned cpu=i<4 ? i : 4+(i&3);
        int t=tm0[ch];
        if (t>=CORAL_CPU_ISOLATE || ((prior&(1u<<i)) &&
            (t>CORAL_CPU_CLEAR || t< -400))) {
            d.tripped|=1u<<i;
            d.isolated|=1u<<cpu;
        }
        if (t>=CORAL_LMH_HIGH/100) d.hot_domains|=1u<<(cpu>=4);
        // Only the first eight CPU inputs are in the Android thermal HAL.
        if (i<8 && t>=CORAL_HAL_SEVERE) d.severe|=1u<<cpu;
        if (i<8 && t>=CORAL_HAL_SHUTDOWN) d.shutdown=true;
    }
    if (tm0[15]>=CORAL_HAL_SHUTDOWN || gpu1>=CORAL_HAL_SHUTDOWN)
        d.shutdown=true;
    return d;
}

// SM8150 pop-mem-step only acts on policies 4 and 7. The step_wise
// governor changes one cooling state on a rising or falling trend.
// THERMAL_MAX_LIMIT-1 stops at the lowest frequency, before isolation.
static inline unsigned coral_pop_step(unsigned step,unsigned rows,int before,int now)
{
    if (!rows) return 0;
    if (step>=rows) step=rows-1;
    if (now>=CORAL_POP_TRIP && now>before && step+1<rows) ++step;
    if (now<CORAL_POP_TRIP && now<before && step && now>=-400) --step;
    return step;
}

static inline bool coral_cell_trip(int cell100) { return cell100>=CORAL_CELL_SHUTDOWN; }

// Where the governor's thread is: 1 temperatures, 2 TrustZone, 3 loads, 4 clocks, 5
// asleep. And 1 while the cable's thread waits for a register. For the last screen.
__attribute__((unused)) static uint32_t coral_governor_mark,coral_link_mark;

static inline bool coral_sample_current(uint64_t last,uint64_t now,uint64_t limit)
{
    return last && now>=last && limit && now-last<limit;
}
