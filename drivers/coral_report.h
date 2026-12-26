// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// Snapshot read by PID 1. No kernel pointers or machine identifiers.
struct coral_report {
    uint32_t mode, stage, error, vote, branches, source, protocol, status, tx, rx;
    uint32_t pins, rsc, slots, id, version, ready, irq, packets, contacts, last;
    uint32_t rails, spi_irq, invalid;
};
_Static_assert(sizeof(struct coral_report)==92,"coral report ABI");

enum coral_stage {
    FTS_DISABLED, FTS_MAP, FTS_DATABASE, FTS_CLOCK, FTS_ENGINE, FTS_IDENTIFY,
    FTS_SENSE, FTS_ACTIVE,
};
