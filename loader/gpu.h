#pragma once
// SPDX-License-Identifier: MIT
#include "layout.h"
#include "../drivers/coral_gpu.h"

// One bit per group of properties that differs from the reviewed tree.
enum gpu_check {
    GPU_CORE=1, GPU_POWER_LEVELS=2, GPU_GMU=4, GPU_SMMU=8, GPU_STREAMS=16,
    GPU_ZAP=32, GPU_CLOCK=64, GPU_SWITCH=128, GPU_RPMH=256, GPU_POOL=512,
};

struct gpu_nodes {
    uint32_t failed;
    uint32_t pool_mib;      // shared pool, zero unless every range is clear
};

// Metadata only. The report must come from inspect() on the same tree.
void gpu_nodes(const void *tree, const struct report *map, struct gpu_nodes *out);
