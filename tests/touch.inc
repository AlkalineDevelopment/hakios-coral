/* SPDX-License-Identifier: GPL-2.0-or-later
 * The survey forbids all writes and SE access. The engine test permits
 * only a single SE4 clock request and release. Registers are synthetic.
 */
typedef struct CoralEngine {
    bool probe, enabled, released;
} CoralEngine;

typedef struct CoralBlock {
    CoralEngine *engine;
    MemoryRegion mem;
    hwaddr base;
    const char *mode;
} CoralBlock;

static uint64_t coral_block_read(void *opaque, hwaddr off, unsigned size)
{
    CoralBlock *b = opaque;
    hwaddr pa = b->base + off;
    g_assert(size == 4 && strcmp(b->mode, "stop"));
    CoralEngine *e = b->engine;
    if (e->probe) {
        if (b->base == 0x890000) {
            g_assert(e->enabled && strcmp(b->mode,"halted"));
            switch (off) {
            case 0x40: return !strcmp(b->mode,"busy");
            case 0x64: return 0;
            case 0x68: return !strcmp(b->mode,"wrong") ? 0x231 : 0x131;
            case 0xe24: case 0xe28: return 0x20100000;
            case 0x800: case 0x804: return 0;
            default: g_assert_not_reached();
            }
        }
        switch (pa) {
        case 0x0015200c: return 0x800003c0u | (e->enabled ? 0x4000 : 0);
        case 0x00117604: return e->enabled && strcmp(b->mode,"halted") ? 1 : 0x80000000;
        case 0x0011761c: return 0x21;
        case 0x18220000: return 0x10700;
        case 0x1822000c: return 0x800c8104;
        case 0x0c3f0010: return 0x1148;
        case 0x85f200a0: return !strcmp(b->mode,"foreign") ? 0x42200 : 0x42100;
        case 0x85f200b8: return 0x41300;
        }
        if (b->base == 0x03d00000) {
            unsigned pin = off / 4096;
            g_assert(!(off % 4096) && ((pin >= 51 && pin <= 54) || pin == 122 ||
                                       (pin >= 126 && pin <= 128)));
            return !strcmp(b->mode,"mux") && pin == 51 ? 4 : 0;
        }
    }
    switch (pa) {
    case 0x0015200c: return 0x3c0;
    case 0x00117004: return 1;
    case 0x00117008: return 0x80000002;
    case 0x00117604: return 0x80000000;
    case 0x0011761c: return 1;
    case 0x00117624: return 1;
    case 0x18220000: return 0x00020001;
    case 0x1822000c: return 0x80008000;
    case 0x18220d18: return 1;
    case 0x0c3f000c: return !strcmp(b->mode,"range") ? 0x85f38000 : 0x85f20000;
    case 0x0c3f0010: return 0x20000;
    case 0x85f20000: return 1;
    case 0x85f20004: return 0x0c0330db;
    case 0x85f20008: return 4;
    case 0x85f2000c: return 2 << 16;
    case 0x85f20018:
    case 0x85f2001c:
    case 0x85f2008c:
    case 0x85f200a4:
    case 0x85f200bc: return 0;
    case 0x85f20090:
    case 0x85f200a8: return 0x616f646c;
    case 0x85f20094: return 0x3431;
    case 0x85f200ac: return !strcmp(b->mode,"duplicate") ? 0x3431 : 0x3731;
    case 0x85f200a0: return 0x40300;
    case 0x85f200b8: return 0x40330;
    }
    if (b->base == 0x03d00000 && (off % 4096 == 0 || off % 4096 == 4)) {
        unsigned pin = off / 4096;
        bool io = off & 4;
        switch (pin) {
        case 51: case 52: case 53: case 54: return io ? 0 : 4;
        case 122: return io ? 1 : 0;
        case 126: case 128: return io ? 0 : 512;
        case 127: return io ? 3 : 512;
        }
    }
    g_assert_not_reached();
}

static void coral_block_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    CoralBlock *b = opaque;
    CoralEngine *e = b->engine;
    g_assert(e->probe && size == 4 && b->base + off == 0x15200c && !e->released);
    g_assert(val == (e->enabled ? 0x800003c0u : 0x800043c0u));
    e->released = e->enabled;
    e->enabled = !e->enabled;
    fprintf(stderr,"Coral test SE4 clock %s\n",e->enabled ? "voted" : "released");
    FILE *trace = fopen("clock.trace","a");
    g_assert(trace);
    fputc(e->enabled ? '+' : '-',trace);
    fclose(trace);
}

static const MemoryRegionOps coral_block_ops = {
    .read = coral_block_read,
    .write = coral_block_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = { .min_access_size = 4, .max_access_size = 4 },
};

static void coral_touch_map(Object *dev, const char *mode)
{
    static const struct { hwaddr base, size; } map[] = {
        { 0x00100000, 0x1f0000 }, { 0x00890000, 0x4000 },
        { 0x03d00000, 0x90000 }, { 0x0c3f0000, 0x1000 },
        { 0x18220000, 0x4000 }, { 0x85f20000, 0x20000 }
    };
    CoralEngine *e = g_new0(CoralEngine, 1);
    e->probe = !strcmp(mode, "se4") || !strcmp(mode, "busy") ||
               !strcmp(mode, "wrong") || !strcmp(mode, "halted") ||
               !strcmp(mode, "foreign") || !strcmp(mode, "mux");
    for (unsigned i = 0; i < ARRAY_SIZE(map); i++) {
        CoralBlock *b = g_new0(CoralBlock, 1);
        b->engine = e;
        b->base = map[i].base;
        b->mode = mode;
        memory_region_init_io(&b->mem, dev, &coral_block_ops, b, "coral-touch", map[i].size);
        memory_region_add_subregion_overlap(get_system_memory(), b->base, &b->mem, 2);
    }
}
