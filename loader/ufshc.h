// SPDX-License-Identifier: MIT
#pragma once
#include "layout.h"

#include "ufs_regs.h"

struct ufs_regs {
    uint32_t cap, ver, enable, status, base, high, run, doorbell, task_run, task_doorbell;
};
_Static_assert(sizeof(struct ufs_regs) == 40, "complete UFS snapshot");

static inline uint64_t ticks(void)
{
    uint64_t t;
    __asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(t) :: "memory");
    return t;
}
void snapshot(struct ufs_regs *r);
bool idle(const struct ufs_regs *r);
