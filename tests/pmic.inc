/* SPDX-License-Identifier: GPL-2.0-or-later
 * Local extension to QEMU virt.c. Synthetic PM8150 v5 observer responses
 * for the Coral buttons only. Never part of a boot image. Deliberately fail
 * on unexpected accesses, including write opcodes or mapped write channels.
 */
typedef struct CoralObserver {
    uint64_t data;
    unsigned polls;
} CoralObserver;

typedef struct CoralPmic {
    MemoryRegion iomem;
    CoralObserver pon, gpio;
    bool denied, active;
} CoralPmic;

#define CORAL_OBS 0x2200000
#define CORAL_PON_APID 37u
#define CORAL_GPIO_APID 83u

static CoralObserver *coral_observer(CoralPmic *p, hwaddr off)
{
    switch ((off - CORAL_OBS) / 0x80) {
    case CORAL_PON_APID: return &p->pon;
    case CORAL_GPIO_APID: return &p->gpio;
    default: g_assert_not_reached();
    }
}

static uint64_t coral_spmi_read(void *opaque, hwaddr off, unsigned size)
{
    CoralPmic *p = opaque;
    g_assert(size == 4);
    if (off == 0x40000) {
        return 0x50000000;
    }
    if (off == 0x40004) {
        return 128;
    }
    if (off >= 0x40900 && off < 0x40900 + 128 * 4) {
        switch ((off - 0x40900) / 4) {
        case CORAL_PON_APID: return 0x008 << 8;
        case CORAL_GPIO_APID: return 0x0c5 << 8;
        default: return 0;
        }
    }
    if (off == 0xa700 + 4 * CORAL_PON_APID || off == 0xa700 + 4 * CORAL_GPIO_APID) {
        return 0;
    }
    CoralObserver *o = coral_observer(p, off);
    switch (off % 0x80) {
    case 0x08: return p->denied ? 5 : 1;
    case 0x18: return (uint32_t)o->data;
    case 0x1c: return o->data >> 32;
    default: g_assert_not_reached();
    }
}

static void coral_spmi_cmd(void *opaque, hwaddr off, uint64_t cmd, unsigned size)
{
    CoralPmic *p = opaque;
    CoralObserver *o = coral_observer(p, off);
    bool pon = o == &p->pon;
    g_assert(size == 4 && off % 0x80 == 0 && (cmd & ~0xff7ULL) == (1u << 27));
    switch (cmd & 0xff7) {
    case 0x041: /* type and subtype */
        o->data = pon ? 0x0401 : 0x1010;
        break;
    case 0x107:
    case 0x181:
        g_assert(pon);
        o->data = 0;
        break;
    case 0x407: /* enabled GPIO input, pulled up */
        g_assert(!pon);
        o->data = (0x80ULL << 48) | 0x100;
        break;
    case 0x100: { /* live inputs, counted separately per peripheral */
        unsigned n = ++o->polls;
        bool power = p->active && n >= 470 && n < 488;
        bool up = p->active && n >= 530 && n < 548;
        bool down = p->active && n >= 590 && n < 608;
        o->data = pon ? power | (down << 1) : !up;
        break;
    }
    default:
        g_assert_not_reached();
    }
}

static const MemoryRegionOps coral_spmi_ops = {
    .read = coral_spmi_read,
    .write = coral_spmi_cmd,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = { .min_access_size = 4, .max_access_size = 4 },
};

static void coral_add_pmic(Object *dev, const char *mode)
{
    CoralPmic *p = g_new0(CoralPmic, 1);
    p->denied = !strcmp(mode, "denied");
    p->active = !strcmp(mode, "keys");
    g_assert(p->denied || p->active || !strcmp(mode, "idle"));
    memory_region_init_io(&p->iomem, dev, &coral_spmi_ops, p, "coral-spmi", 0x2210000);
    memory_region_add_subregion_overlap(get_system_memory(), 0xc400000, &p->iomem, 2);
}
