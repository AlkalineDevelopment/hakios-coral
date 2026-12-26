/* SPDX-License-Identifier: GPL-2.0-or-later
 * The single page containing the Pixel's primary TE input. No output,
 * interrupt configuration or DSI writes are permitted by this fixture.
 */
#include "qemu/timer.h"

typedef struct CoralPanel {
    MemoryRegion region;
    const char *mode;
} CoralPanel;

static uint64_t coral_panel_read(void *opaque, hwaddr off, unsigned size)
{
    CoralPanel *p = opaque;
    const char *mode = p->mode;
    if (size != 4 || !strcmp(mode, "forbid")) {
        abort();
    }
    if (!off) {
        return !strcmp(mode, "mux") ? 0 : !strcmp(mode, "output") ? 0x204 : 4;
    }
    if (off != 4 || !strcmp(mode, "mux") || !strcmp(mode, "output")) {
        abort();
    }
    if (!strcmp(mode, "quiet")) {
        return 0;
    }
    if (!strcmp(mode, "stuck")) {
        return 1;
    }
    int64_t period = !strcmp(mode, "hz60") ? 16666667 :
                     !strcmp(mode, "other") ? 13333333 : 11111111;
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    if (!strcmp(mode, "lost") && (now / period) % 3 == 0) {
        return 0;
    }
    return now % period < 900000;
}

static void coral_panel_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    abort();
}

static const MemoryRegionOps coral_panel_ops = {
    .read = coral_panel_read,
    .write = coral_panel_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = { .min_access_size = 4, .max_access_size = 4 },
};

static void coral_panel_map(Object *dev, const char *mode)
{
    CoralPanel *p = g_new0(CoralPanel, 1);
    p->mode = mode;
    memory_region_init_io(&p->region, dev, &coral_panel_ops, p, "coral.panel", 0x1000);
    memory_region_add_subregion_overlap(get_system_memory(), 0x03908000, &p->region, 1);
}
