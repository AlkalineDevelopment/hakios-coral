// SPDX-License-Identifier: MIT
// Single writer under the DSU strategy mutex. No offsets or file names.
#pragma once
#include <stdint.h>

struct coral_io_stats {
    uint64_t busy, wait, verify;
    unsigned requests, overlapped, peak;
};

static inline unsigned coral_io_pct(uint64_t part,uint64_t whole)
{
    if (!whole || part>whole) return 0;
    return (unsigned)((part*100+whole/2)/whole);
}

// Keep a coherent snapshot for the display. Time is in tenths of a second
// at the checked 19.2 MHz timebase. Field saturation cannot wrap into a
// different counter. The two percentages are shares of busy time.
static inline uint64_t coral_io_encode(const struct coral_io_stats *s)
{
    uint64_t tenths=s->busy/1920000;
    return (tenths>99999 ? 99999 : tenths) |
        (uint64_t)coral_io_pct(s->wait,s->busy)<<20 |
        (uint64_t)coral_io_pct(s->verify,s->busy)<<28 |
        (uint64_t)coral_io_pct(s->overlapped,s->requests)<<36 |
        (uint64_t)(s->peak>999 ? 999 : s->peak)<<44;
}
