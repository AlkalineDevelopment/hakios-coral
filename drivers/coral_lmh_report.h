// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// Snapshot only. No MMIO or secure calls while drawing or in a panic.
struct coral_lmh_report {
    uint32_t status,rate,thermal,events[2];
    int32_t error;
};
