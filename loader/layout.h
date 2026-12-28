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

// Only a pair of banks matching the reviewed geometry qualifies for expansion.
// The lower bank holds all firmware regions, splash, boot image, FDT and DMA space.
#define CORAL_LO       UINT64_C(0x80000000)
#define CORAL_LO_END   UINT64_C(0xbcc00000)
#define CORAL_HI       UINT64_C(0xc0000000)
#define CORAL_HI_END   UINT64_C(0x200000000)
#define CORAL_MD0      UINT64_C(0xc8000000)
#define CORAL_MD0_MAX  UINT64_C(0x70000000)
#define CORAL_DMA      UINT64_C(0xac800000)
#define CORAL_DMA_SIZE UINT64_C(0x0e400000)

struct bank_plan {
    uint64_t low_end, high_start, high_end, pools;
    uint32_t mask;
    bool valid_pools, clear, ready;
};

// The map check does not access the regions it examines.
struct report {
    unsigned banks, fixed, dynamic, reserved;
    uint64_t framebuffer, capacity;
    // Contiguous unreserved prefix starting exactly at ARENA, in bytes.
    uint64_t available;
    struct bank_plan ram;
    bool arena_free, timer, storage, cpus, buttons, touch, panel, tsens, gauge, osm, skin, fcc, lmh;
};
// The SMC fixture has a copy of Google's FDT. Require a physical Coral
// boot CPU as well before enabling any sensor register reads.
static inline bool coral_tsens_allowed(const struct report *r, uint64_t midr)
{
    return r->tsens && (midr&0xff00fff0u)==0x51008050u;
}
bool inspect(const void *tree, size_t available, struct report *result);
void marker(volatile uint32_t *pixels, const struct report *r, unsigned stage,
            unsigned el, unsigned granule, unsigned mhz10);
