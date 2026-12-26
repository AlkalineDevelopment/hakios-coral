// SPDX-License-Identifier: MIT
#include "ufshc.h"

static inline uint32_t read_reg(unsigned offset)
{
    const volatile uint32_t *p = (const volatile uint32_t *)(uintptr_t)(CORAL_UFS_BASE + offset);
    uint32_t value = *p;
    __asm__ volatile("dsb sy" ::: "memory");
    return value;
}

void snapshot(struct ufs_regs *r)
{
    __asm__ volatile("dsb sy" ::: "memory");
    r->cap = read_reg(HC_CAP);
    r->ver = read_reg(HC_VER);
    r->enable = read_reg(HC_HCE);
    r->status = read_reg(HC_HCS);
    r->base = read_reg(HC_LIST);
    r->high = read_reg(HC_LIST_HI);
    r->run = read_reg(HC_RUN);
    r->doorbell = read_reg(HC_DB);
    r->task_run = read_reg(HC_TM_RUN);
    r->task_doorbell = read_reg(HC_TM_DB);
}

bool idle(const struct ufs_regs *r)
{
    // Device present, transfer list ready, neither doorbell set.
    return r->cap && r->cap != UINT32_MAX && r->ver && r->ver < 0x1000 &&
           (r->enable & 1) && (r->status & 3) == 3 && (r->base || r->high) &&
           !(r->base & 1023) && r->run <= 1 && !r->doorbell && !r->task_doorbell;
}
