// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include "coral_lmh_report.h"

struct coral_pass {
    uint32_t ms,fills,verify_ms,clear_ms,wait_ms,ok;
};
struct coral_bench_report {
    uint32_t phase,error,pages,free_mib,allocated_mib,setup_ms,ram_us,mount_us,writer_us;
    uint32_t q[4],mhz[3],mode,die,peak,cell,cuts,faults,guard,fcc;
    uint64_t skin;
    struct coral_lmh_report lmh;
    struct coral_pass pass[4];
};
