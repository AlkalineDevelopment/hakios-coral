// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

#define CORAL_UFS_NODE "/dev/rcoral-gpt"
#define CORAL_UFS_LAST 0x01dc37ffu
#define CORAL_UFS_PAIR 8192u
#define CORAL_UFS_ROUNDS 3u

// Public counters only. Never include partition GUIDs or physical addresses.
struct coral_ufs_report {
    uint32_t result, step, commands, restored;
    uint32_t last, size, matched, rounds;
    uint32_t geometry, detail, extents, verified;
    uint32_t slots, data_first, data_last, usable_last, backup_gap, mirrors, blank16;
    uint32_t issued, pending, hc_status, hc_events, mhz[3];
};
