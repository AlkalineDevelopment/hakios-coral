// SPDX-License-Identifier: MIT
#pragma once
#include "layout.h"

// Standard UFSHCI registers. Offset units are bytes.
enum {
    HC_CAP=0x00, HC_VER=0x08, HC_HCE=0x34, HC_HCS=0x30, HC_LIST=0x50,
    HC_LIST_HI=0x54, HC_RUN=0x60, HC_DB=0x58, HC_TM_RUN=0x80, HC_TM_DB=0x78,
};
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
