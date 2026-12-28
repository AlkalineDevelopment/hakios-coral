// SPDX-License-Identifier: MIT
// One atomic sample for both the kernel console and the read-only sysctl.
#pragma once
#include <stdint.h>

static inline uint64_t coral_tsens_sample(uint16_t seq, uint16_t count, int16_t peak, int16_t hot)
{
    return (uint64_t)seq<<48 | (uint64_t)count<<32 | (uint64_t)(uint16_t)peak<<16 | (uint16_t)hot;
}

static inline unsigned coral_tsens_seq(uint64_t v) { return (uint16_t)(v>>48); }
static inline unsigned coral_tsens_count(uint64_t v) { return (uint16_t)(v>>32); }
static inline int coral_tsens_peak(uint64_t v) { return (int16_t)(v>>16); }
static inline int coral_tsens_now(uint64_t v) { return (int16_t)v; }
