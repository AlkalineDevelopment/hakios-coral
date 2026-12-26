// SPDX-License-Identifier: MIT
#include "layout.h"

#define READ(reg) ({ uint64_t v_; __asm__ volatile("mrs %0," #reg : "=r"(v_)); v_; })
extern __attribute__((visibility("hidden"))) const uint8_t image_start[];
static void wait_seconds(unsigned seconds)
{
    uint64_t now = READ(cntvct_el0), ticks = READ(cntfrq_el0) * seconds;
    while (READ(cntvct_el0) - now < ticks) __asm__ volatile("yield");
}

static void reset(void)
{
    register uint64_t fid __asm__("x0") = 0x84000009; // PSCI SYSTEM_RESET
    __asm__ volatile("dsb sy; smc #0" : "+r"(fid) : : "memory", "x1", "x2", "x3");
    for (;;) __asm__ volatile("wfe");
}

void coral_main(const void *tree)
{
    // Only the previously observed Pixel handoff locations. If different, do
    // not even dereference the tree. A rejected entry parks in start.S.
    uintptr_t addr = (uintptr_t)tree;
    uintptr_t image = (uintptr_t)image_start;
    if (addr != 0x84500000 || image < 0x80000000 || image > addr - IMAGE_MAX) return;
    struct report r;
    if (!inspect(tree, FDT_MAX, &r)) return;
    const unsigned granule = (READ(id_aa64mmfr0_el1) >> 20) & 15;
    const unsigned freq = READ(cntfrq_el0);
    marker((volatile uint32_t *)r.framebuffer, &r, 1, READ(CurrentEL) >> 2, granule, freq/100000);
    __asm__ volatile("dsb sy" ::: "memory");
    wait_seconds(45);
    reset();
}
