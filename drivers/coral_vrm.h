// SPDX-License-Identifier: MIT
// SM8150 RPMh command database. Only two named regulator entries are consumed.
// All reads are aligned 32-bit loads, including when ABL leaves the MMU off.
#pragma once
#include <stdbool.h>
#include <stdint.h>

struct coral_rails {
    uint32_t digital, analog;
};

enum coral_db_result {
    CORAL_DB_OK = 0, CORAL_DB_LOCATION, CORAL_DB_HEADER, CORAL_DB_TABLE,
    CORAL_DB_ENTRY, CORAL_DB_NOT_FOUND,
};

static inline bool coral_db_range(uint32_t base, uint32_t bytes)
{
    // The FDT guard verifies the fixed XBL/AOP no-map reservation separately.
    return !(base & 3) && !(bytes & 3) && bytes >= 144 && bytes <= 0x20000 &&
           base >= 0x85e00000 && base <= 0x85f40000 - bytes;
}

typedef uint32_t (*coral_db_read)(uintptr_t mapping, unsigned offset);

static inline enum coral_db_result coral_lookup(uintptr_t mapping, uint32_t bytes,
                                                coral_db_read reg, struct coral_rails *out)
{
    *out = (struct coral_rails){0};
    if (!mapping || mapping % 4 || bytes % 4 || bytes < 144 || bytes > 0x20000 ||
        mapping > UINTPTR_MAX - bytes) return CORAL_DB_LOCATION;
    if (reg(mapping,0)!=1 || reg(mapping,4)!=0x0c0330db || reg(mapping,140)&1)
        return CORAL_DB_HEADER;
    struct coral_rails rails = {0};
    for (unsigned i=0; i<8; ++i) {
        const uint32_t h=8+16*i, key=reg(mapping,h), layout=reg(mapping,h+4);
        unsigned kind=key & 65535, count=layout >> 16;
        if (!kind) break;
        if (kind!=4) continue;
        uint32_t entries=144+(key>>16), aux=144+(layout&65535);
        if (entries%4 || entries>bytes || count>512 || count>(bytes-entries)/24 || aux>bytes)
            return CORAL_DB_TABLE;
        for (unsigned j=0; j<count; ++j) {
            uint32_t off=entries+j*24;
            if (reg(mapping,off)!=0x616f646c) continue; // "ldoa"
            uint32_t tail=reg(mapping,off+4);
            if (tail!=0x3431 && tail!=0x3731) continue; // "14" or "17", zero-padded
            uint32_t addr=reg(mapping,off+16), data=reg(mapping,off+20);
            uint32_t *target=tail==0x3431 ? &rails.digital : &rails.analog;
            if (*target || (addr>>16)!=4 || (addr&15) || (data>>16)>bytes-aux ||
                (data&65535)>bytes-aux-(data>>16)) return CORAL_DB_ENTRY;
            *target=addr;
        }
    }
    if (!rails.digital || !rails.analog) return CORAL_DB_NOT_FOUND;
    if (rails.digital==rails.analog) return CORAL_DB_ENTRY;
    *out=rails;
    return CORAL_DB_OK;
}
