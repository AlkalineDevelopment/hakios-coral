// SPDX-License-Identifier: MIT
// SM8150 RPMh command database. Resolve only the exact pair for each consumer.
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

static inline enum coral_db_result coral_lookup_pair(uintptr_t mapping,uint32_t bytes,
        coral_db_read reg,struct coral_rails *out,bool isens)
{
    *out = (struct coral_rails){0};
    if (!mapping || mapping % 4 || bytes % 4 || bytes < 144 || bytes > 0x20000 ||
        mapping > UINTPTR_MAX - bytes) return CORAL_DB_LOCATION;
    if (reg(mapping,0)!=1 || reg(mapping,4)!=0x0c0330db || reg(mapping,140)&1)
        return CORAL_DB_HEADER;
    struct coral_rails rails = {0};
    // Little-endian, zero-padded "ldoa12"/"ldoa5" or "ldoa14"/"ldoa17".
    uint32_t first=isens ? 0x3231 : 0x3431, second=isens ? 0x35 : 0x3731;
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
            if (tail!=first && tail!=second) continue;
            uint32_t addr=reg(mapping,off+16), data=reg(mapping,off+20);
            uint32_t *target=tail==first ? &rails.digital : &rails.analog;
            if (*target || (addr>>16)!=4 || (addr&15) || (data>>16)>bytes-aux ||
                (data&65535)>bytes-aux-(data>>16)) return CORAL_DB_ENTRY;
            *target=addr;
        }
    }
    if (!rails.digital || !rails.analog) return CORAL_DB_NOT_FOUND;
    if (rails.digital==rails.analog) return CORAL_DB_ENTRY;
    if (isens) {
        // Reject any alias with another resource in this database, even
        // if only one of the two names is a recognized regulator.
        unsigned matches=0;
        for (unsigned i=0;i<8;i++) {
            unsigned h=8+16*i,key=reg(mapping,h);
            if (!(key&65535)) break;
            if ((key&65535)!=4) continue;
            unsigned start=144+(key>>16),n=reg(mapping,h+4)>>16;
            if (start%4 || start>bytes || n>512 || n>(bytes-start)/24) return CORAL_DB_TABLE;
            for (unsigned j=0;j<n;j++) {
                unsigned addr=reg(mapping,start+24*j+16)&~15u;
                if (addr==rails.digital || addr==rails.analog) ++matches;
            }
        }
        if (matches!=2 || rails.digital==0x42100 || rails.digital==0x41300 ||
            rails.analog==0x42100 || rails.analog==0x41300) return CORAL_DB_ENTRY;
    }
    *out=rails;
    return CORAL_DB_OK;
}

static inline enum coral_db_result coral_lookup(uintptr_t mapping, uint32_t bytes,
                                                coral_db_read reg, struct coral_rails *out)
{
    return coral_lookup_pair(mapping,bytes,reg,out,false);
}
