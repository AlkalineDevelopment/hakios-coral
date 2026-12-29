// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

#define CORAL_UFS_NODE "/dev/rcoral-gpt"
#define CORAL_UFS_LAST 0x01dc37ffu
#define CORAL_UFS_PAIR 8192u
#define CORAL_UFS_ROUNDS 3u

// link_note, with the link as ABL left it: auto-hibernate armed, an older
// fatal event, a refused read, or not one of two lanes in a fast mode.
enum { CORAL_LINK_ASLEEP=1, CORAL_LINK_EVENT, CORAL_LINK_REFUSED, CORAL_LINK_SHAPE };
// result: no UIC completion, a refused write, no power event, a rejected or
// broken change, a different readback. The link state is unknown after these.
enum { CORAL_LINK_UIC=120, CORAL_LINK_SET, CORAL_LINK_POWER, CORAL_LINK_STATUS, CORAL_LINK_READBACK };

// Public counters only. Never include partition GUIDs or physical addresses.
struct coral_ufs_report {
    uint32_t result, step, commands, restored;
    uint32_t last, size, matched, rounds;
    uint32_t geometry, detail, extents, verified;
    uint32_t slots, data_first, data_last, usable_last, backup_gap, mirrors, blank16;
    uint32_t issued, pending, hc_status, hc_events, mhz[3];
    // Lanes tx/rx active, connected here, connected on the device, then gears.
    // Three bits each. Series in 24..25, rx mode in 26..28, tx mode in 29..31.
    uint32_t link, link_was, link_note, link_us;
};
