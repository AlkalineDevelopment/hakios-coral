// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

// Only the primary GPT at LBA 1 and its immediately following entries.
// This port accepts 4 KiB logical blocks and at most 128 entries.
#define GPT_BLOCK 4096u
#define GPT_SLOTS 128u
#define GPT_ENTRY 128u
#define GPT_PAGES (GPT_SLOTS * GPT_ENTRY / GPT_BLOCK)

struct gpt_header {
    uint32_t first, last, count, crc;
};
struct match_result {
    uint32_t used, matched, mismatched, boot_blocks, super_blocks, data_blocks;
};

bool primary(const uint8_t *block, uint32_t last_lba, struct gpt_header *h);
bool partitions(const uint8_t *entries, size_t bytes, const struct gpt_header *h,
                struct match_result *result);

// Validate the secondary header against an already validated primary.
// Only a one-block entry array inside the four reserved tail blocks is supported.
bool backup_entries(const uint8_t *front, const uint8_t *back, uint32_t last_lba,
                    uint32_t *entries_lba);
