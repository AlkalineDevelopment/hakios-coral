// SPDX-License-Identifier: MIT
#pragma once
#include "ufshc.h"
#include "gpt.h"

struct media_result {
    uint32_t code, step, commands, restored;
    uint32_t last_lba, block_size, header_ok, entries_ok;
    struct match_result table;
};

void inspect_media(const struct ufs_regs *r, struct media_result *result);
