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
// The fuel gauge reports hundredths of a degree. OSM consumes tenths.
enum { CORAL_CELL_CLEAR=380, CORAL_CELL_STEP=400, CORAL_CELL_MIN=410, CORAL_CELL_RESET=420 };
static inline bool coral_cell_trip(int cell100) { return cell100<0 || cell100>=CORAL_CELL_RESET*10; }

static inline bool coral_sample_current(uint64_t last,uint64_t now,uint64_t limit)
{
    return last && now>=last && limit && now-last<limit;
}
