// SPDX-License-Identifier: MIT
// What the GPU may do: speed by heat and load, memory per program, and when
// to go back to the software renderer. Plain arithmetic, tested on the host.
#pragma once
#include <stdbool.h>
#include <stdint.h>

// ---- heat ----------------------------------------------------------------
// Tenths of a degree, as TSENS reports them. Google steps the GPU down from
// 85 C on every 10 ms sample. The board powers off at 125 C.
enum {
    CORAL_GPU_WARM=850, CORAL_GPU_COOL=800, CORAL_GPU_HOLD=1100, CORAL_GPU_RESUME=1000,
    CORAL_GPU_RISE=100,         // Cool samples in a row for one level up, about 1 s
    CORAL_GPU_STALE_MS=200,     // A sample older than this counts as missing
};

struct coral_gpu_heat {
    unsigned ceiling,cool;
    bool hold;                  // No new work. Also true until the first good sample.
};

// One governor sample. Without both sensors the slowest speed remains, and
// a hold ends only on a real reading.
static inline void coral_gpu_heat_sample(struct coral_gpu_heat *h,unsigned top,bool valid,int hottest)
{
    if (!valid || !h->ceiling) {
        h->hold=h->hold || !h->ceiling;
        h->ceiling=1;
        h->cool=0;
        if (!valid) return;
    }
    if (hottest>=CORAL_GPU_HOLD) h->hold=true;
    else if (hottest<=CORAL_GPU_RESUME) h->hold=false;
    if (hottest>=CORAL_GPU_WARM) {
        if (h->ceiling>1) --h->ceiling;
        h->cool=0;
    } else if (hottest>CORAL_GPU_COOL) h->cool=0;
    else if (h->ceiling<top && ++h->cool>=CORAL_GPU_RISE) {
        ++h->ceiling;
        h->cool=0;
    }
}

// ---- load ----------------------------------------------------------------
// Up at once, down one level after a quarter of a second below the mark.
enum { CORAL_GPU_TICK_MS=50, CORAL_GPU_TARGET=75, CORAL_GPU_PATIENCE=5 };
struct coral_gpu_load { unsigned idle; };

static inline unsigned coral_gpu_pick(struct coral_gpu_load *l,const uint32_t *khz,unsigned level,
                                      unsigned ceiling,unsigned busy)
{
    if (busy>100) busy=100;
    if (ceiling<1) ceiling=1;
    unsigned want=1;
    while (want<ceiling && (uint64_t)khz[want]*CORAL_GPU_TARGET<(uint64_t)khz[level]*busy) ++want;
    if (busy>=95 && want==level && level<ceiling) want=level+1;
    if (level>ceiling) { l->idle=0; return ceiling; }
    if (want>=level) { l->idle=0; return want; }
    if (++l->idle<CORAL_GPU_PATIENCE) return level;
    l->idle=0;
    return level-1;
}

// ---- memory --------------------------------------------------------------
// Clients' own buffers are ordinary XNU pages, wired and write-combined.
// Imported surfaces belong to IOSurface and are not counted here.
#define CORAL_GPU_MIB UINT64_C(1048576)
#define CORAL_GPU_TOTAL    (1024*CORAL_GPU_MIB)
#define CORAL_GPU_RESERVE  (256*CORAL_GPU_MIB)     // Only for the two system programs
#define CORAL_GPU_EACH     (384*CORAL_GPU_MIB)     // Any other program
#define CORAL_GPU_BUFFER   (256*CORAL_GPU_MIB)

static inline bool coral_gpu_admit(uint64_t bytes,uint64_t client,uint64_t total,bool system)
{
    if (!bytes || bytes>CORAL_GPU_BUFFER || total>CORAL_GPU_TOTAL || bytes>CORAL_GPU_TOTAL-total) return false;
    if (system) return true;
    return client<=CORAL_GPU_EACH && bytes<=CORAL_GPU_EACH-client &&
           total+bytes<=CORAL_GPU_TOTAL-CORAL_GPU_RESERVE;
}

// ---- the way back --------------------------------------------------------
// Two deaths of the window server within five minutes. Seconds since boot,
// so zero means none yet.
enum { CORAL_GPU_DEATHS_S=300 };
struct coral_gpu_deaths { unsigned count,last; bool withdrawn; };

static inline bool coral_gpu_death(struct coral_gpu_deaths *d,unsigned seconds)
{
    if (d->withdrawn) return false;
    if (!seconds) seconds=1;
    bool again=d->count && seconds-d->last<=CORAL_GPU_DEATHS_S;
    d->last=seconds;
    if (d->count<UINT32_MAX) ++d->count;
    if (again) d->withdrawn=true;
    return again;
}
