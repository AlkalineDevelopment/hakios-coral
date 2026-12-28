// SPDX-License-Identifier: MIT
// Limits for supervised lab trials only. XNU has no production Pixel
// cooling policy. On a trip, give control back to stock Android.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "coral_tsens.h"

static inline bool coral_die_trip(int hot10,bool active)
{
    return hot10>=(active ? 800 : 700);
}
static inline bool coral_cell_trip(int cell100) { return cell100<0 || cell100>=4000; }

static inline bool coral_sample_current(uint64_t last,uint64_t now,uint64_t limit)
{
    return last && now>=last && limit && now-last<limit;
}
