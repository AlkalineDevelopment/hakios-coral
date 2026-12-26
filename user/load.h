// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define WORKER_COUNT 8u
#define BLOCK_MIB 256u
#define WORKING_MIB (WORKER_COUNT * BLOCK_MIB)
#define PAGE_BYTES 16384u
#define PATTERN_PAGES (WORKING_MIB * 1048576u / PAGE_BYTES)

struct load_result {
    uint32_t observed, workers, pages, mismatches, error, first;
};
extern struct load_result load_result;
bool run_load(void);
