#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define CORAL_FB        UINT64_C(0x9c400000)
#define CORAL_FB_BYTES  UINT64_C(0x02400000)
#define WIDTH           1440u
#define HEIGHT          3040u
#define PITCH           (WIDTH * 4u)
#define FRAME_BYTES     (PITCH * HEIGHT)
#define ARENA           UINT64_C(0x100000000)
#define ARENA_BYTES     UINT64_C(0x40000000)
#define FDT_MAX         0x200000u
#define IMAGE_MAX       0x4000000u
#define CORAL_VTIMER_PPI 3u
#define CORAL_UFS_BASE   0x01d84000u

// The map check does not access the regions it examines.
struct report {
    unsigned banks, fixed, dynamic, reserved;
    uint64_t framebuffer, capacity;
    // Contiguous unreserved prefix starting exactly at ARENA, in bytes.
    uint64_t available;
    bool arena_free;
};
bool inspect(const void *tree, size_t available, struct report *result);
void marker(volatile uint32_t *pixels, const struct report *r, unsigned stage,
            unsigned el, unsigned granule, unsigned mhz10);
// Call only after inspect() validates the full tree.
bool kernel_timer(const void *tree);
bool storage_node(const void *tree);
bool button_nodes(const void *tree);
bool touch_nodes(const void *tree);
bool cpu_nodes(const void *tree);
