// SPDX-License-Identifier: MIT
#pragma once

struct coral_data_report {
    uint64_t reads,writes,flushes,ticks;
    unsigned state,code;
};
