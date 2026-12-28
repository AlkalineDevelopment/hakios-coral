// SPDX-License-Identifier: MIT
#pragma once
#include "../drivers/coral_ufs_report.h"
#include "../drivers/coral_tsens.h"

struct storage_test {
    struct coral_ufs_report kernel;
    unsigned error, pairs;
    uint64_t before, after;
};
bool show_storage(const struct storage_test *test);
