// SPDX-License-Identifier: MIT
// Display-only observations for the physical startup. No raw user strings,
// no stored temperature values and no input to clock control or watchdogd.
#pragma once
#include "coral_hid_temp.h"
#include "coral_heartbeat.h"
#include "coral_migration.h"

struct coral_temp_transfers {
    uint64_t last[CORAL_TEMP_COUNT];
    unsigned errors;
};

struct coral_service_health {
    unsigned thermal, migrator;
    unsigned recent, direct, errors, age;
    unsigned tm_exits, dm_exits, dm_status;
    uint64_t dm_kill;
    uint64_t missing;
    unsigned reason;
};

// Store one timestamp and caller per product. A copy to an intermediary
// proves transport only. It does not count as a direct read by the new PID.
static inline void coral_track_transfer(struct coral_temp_transfers *stats,unsigned channel,
                                         unsigned pid,unsigned seconds,bool ok)
{
    if (channel>=CORAL_TEMP_COUNT) return;
    if (!ok) {
        __atomic_fetch_add(&stats->errors,1,__ATOMIC_RELAXED);
        return;
    }
    if (!pid) return;
    uint64_t word=((uint64_t)seconds<<32)|pid;
    uint64_t old=__atomic_load_n(&stats->last[channel],__ATOMIC_RELAXED);
    while ((old>>32)<=seconds && !__atomic_compare_exchange_n(&stats->last[channel],
        &old,word,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED)) {}
}

static inline void coral_read_transfers(struct coral_service_health *out,
                                        const struct coral_temp_transfers *stats,unsigned now)
{
    out->recent=out->direct=0;
    out->age=UINT32_MAX;
    out->errors=__atomic_load_n(&stats->errors,__ATOMIC_RELAXED);
    for (unsigned i=0;i<CORAL_TEMP_COUNT;i++) {
        uint64_t v=__atomic_load_n(&stats->last[i],__ATOMIC_RELAXED);
        unsigned second=(unsigned)(v>>32);
        if (!v || second>now) continue;
        unsigned age=now-second;
        if (age<out->age) out->age=age;
        if (age<30) {
            out->recent++;
            if ((unsigned)v==out->thermal) out->direct++;
        }
    }
}

// Save transport evidence while the exiting PID is still known. A later
// sample can already belong to the replacement. Keep the two counts in
// the same word as the PID so the reader can reject a mismatched sample.
static inline uint64_t coral_tm_delivery(const struct coral_temp_transfers *stats,
                                          unsigned pid,unsigned now)
{
    struct coral_service_health h={.thermal=pid};
    coral_read_transfers(&h,stats,now);
    return ((uint64_t)pid<<32)|(h.recent<<8)|h.direct;
}

// Classify a bounded watchdog reason, if one was actually supplied.
// A generic timeout and an explicit list of missing channels are distinct.
enum { CORAL_WHY_NONE, CORAL_WHY_OTHER, CORAL_WHY_CHECKIN, CORAL_WHY_MISSING };
static inline unsigned coral_watch_context(const char *s,unsigned n,uint64_t *missing)
{
    *missing=0;
    if (!s || !n || n>1024 || !*s) return CORAL_WHY_NONE;
    *missing=coral_watch_sensors(s,n);
    if (*missing&~CORAL_SENSOR_FIELD) return CORAL_WHY_MISSING;
    static const char failed[]="no successful checkins";
    for (unsigned i=0;i+sizeof(failed)-1<=n && s[i];i++)
        if (!memcmp(s+i,failed,sizeof(failed)-1)) return CORAL_WHY_CHECKIN;
    return CORAL_WHY_OTHER;
}
