// SPDX-License-Identifier: MIT
#include "pixels.h"
#include "ufshc.h"
#include <string.h>

#define READ(reg) ({ uint64_t v_; __asm__ volatile("mrs %0," #reg : "=r"(v_)); v_; })
#define FREQ UINT64_C(19200000)
extern __attribute__((visibility("hidden"))) const uint8_t image_start[], image_end[];
extern void reset_on_fault(void);
extern _Noreturn void storage_reset(void);

static void pause_ticks(uint64_t n)
{
    const uint64_t start = ticks();
    while (ticks() - start < n) __asm__ volatile("yield");
}

static void field(volatile uint32_t *fb, unsigned y, const char *caption, uint32_t value)
{
    char digits[9];
    digits[8] = 0;
    for (unsigned i = 0; i < 8; i++, value >>= 4)
        digits[7-i] = "0123456789ABCDEF"[value & 15];
    label(fb, SIDE, y, 12, MUTED, caption);
    label(fb, 700, y, 13, WHITE, digits);
}

#ifdef CORAL_GPT
#include "media.h"
volatile struct media_result media_report;
static void draw_media(volatile uint32_t *fb, const struct media_result *r)
{
    const bool good = !r->code && r->entries_ok && r->restored;
    const uint32_t color = good ? MINT : AMBER;
    fill(fb, 0, 0, WIDTH, HEIGHT, DARK);
    fill(fb, 0, 0, WIDTH, 26, color);
    fill(fb, 0, HEIGHT-26, WIDTH, 26, color);
    label(fb, SIDE, 160, 12, color, "HAKIOS / CORAL");
    label(fb, SIDE, 340, 23, WHITE, "LUN0 GPT");
    fill(fb, SIDE, 622, WIDTH-2*SIDE, 162, color);
    label(fb, SIDE+42, 658, 13, DARK, good ? "15 / 15 MATCH" : "CHECK RESULT");
    field(fb,  922, "RESULT", r->code);
    field(fb, 1084, "STEP", r->step);
    field(fb, 1246, "CMDS", r->commands);
    field(fb, 1408, "LAST", r->last_lba);
    field(fb, 1570, "BLOCK", r->block_size);
    field(fb, 1732, "HDR CRC", r->header_ok);
    field(fb, 1894, "GPT CRC", r->entries_ok);
    field(fb, 2056, "PARTS", r->table.used);
    field(fb, 2218, "MATCH", r->table.matched);
    field(fb, 2380, "RESTORE", r->restored);
    fill(fb, SIDE, 2570, WIDTH-2*SIDE, 4, MUTED);
    label(fb, SIDE, 2680, 11, color, "NO MEDIA WRITES");
    label(fb, SIDE, 2850, 10, MUTED, "HEX / RESET 30 S");
}
#else
static void draw(volatile uint32_t *fb, const struct ufs_regs *r, bool permitted, bool stable)
{
    const bool ready = permitted && stable && idle(r);
    const uint32_t color = ready ? MINT : AMBER;
    fill(fb, 0, 0, WIDTH, HEIGHT, DARK);
    fill(fb, 0, 0, WIDTH, 26, color);
    fill(fb, 0, HEIGHT-26, WIDTH, 26, color);
    label(fb, SIDE, 160, 12, color, "HAKIOS / CORAL");
    label(fb, SIDE, 340, 23, WHITE, "UFS REGS");
    fill(fb, SIDE, 622, WIDTH-2*SIDE, 162, color);
    label(fb, SIDE+42, 658, 13, DARK, !permitted ? "NO ACCESS" :
          !stable ? "CHANGED" : ready ? "IDLE / READY" : "CHECK STATE");
    field(fb,  922, "CAP", r->cap);
    field(fb, 1084, "VER", r->ver);
    field(fb, 1246, "ENABLE", r->enable);
    field(fb, 1408, "STATUS", r->status);
    field(fb, 1570, "LIST LO", r->base);
    field(fb, 1732, "LIST HI", r->high);
    field(fb, 1894, "RUN", r->run);
    field(fb, 2056, "BELL", r->doorbell);
    field(fb, 2218, "TM RUN", r->task_run);
    field(fb, 2380, "TM BELL", r->task_doorbell);
    fill(fb, SIDE, 2570, WIDTH-2*SIDE, 4, MUTED);
    label(fb, SIDE, 2680, 11, color, "NO DMA / NO WRITES");
    label(fb, SIDE, 2850, 10, MUTED, "RESET AFTER 30 S");
}

#endif

// Only the VM reads this copy. It lives in the temporary loader's own BSS.
volatile struct { struct ufs_regs regs; uint32_t stable, ready, done; } evidence;

void coral_main(const void *tree)
{
    uintptr_t addr = (uintptr_t)tree;
    const uintptr_t start = (uintptr_t)image_start, end = (uintptr_t)image_end;
    if (addr != 0x84500000 || start < 0x80000000 || start > addr - IMAGE_MAX ||
        (start & 4095) || end <= start || end > addr || end - start > IMAGE_MAX) return;
    struct report map;
    if (!inspect(tree, FDT_MAX, &map)) return;
    reset_on_fault();
    bool allowed = map.arena_free && storage_node(tree) && kernel_timer(tree) &&
                   READ(cntfrq_el0) == FREQ && !(READ(mpidr_el1) & 0xff00ffffffULL);
    struct ufs_regs first = {0}, second = {0};
    if (allowed) {
        snapshot(&first);
        pause_ticks(FREQ / 100);
        snapshot(&second);
    }
    bool stable = allowed && !memcmp(&first, &second, sizeof(first));
#ifdef CORAL_GPT
    struct media_result result = {.code=1};
    if (stable && idle(&second)) inspect_media(&second, &result);
    draw_media((volatile uint32_t *)map.framebuffer, &result);
    media_report = result;
#else
    draw((volatile uint32_t *)map.framebuffer, &second, allowed, stable);
#endif
    evidence.regs = second;
    evidence.stable = stable;
    evidence.ready = stable && idle(&second);
    __asm__ volatile("dsb sy" ::: "memory");
    evidence.done = 1;
    pause_ticks(30 * FREQ);
    storage_reset();
}
