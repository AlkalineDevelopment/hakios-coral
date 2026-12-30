// SPDX-License-Identifier: APSL-2.0
// GPU addresses and page tables. The allocator follows HakiOS adreno.c
// (hakios_gpu_address and its free list), see NOTICE.md. Every table exists
// before the first buffer, so a mapping can never fail for want of one.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define CORAL_GPU_VA        UINT64_C(0x40000000)    // Above the driver's own blocks, below 4 GiB
#define CORAL_GPU_VA_BYTES  UINT64_C(0x80000000)
#define CORAL_GPU_GRANULE   UINT64_C(0x10000)
#define CORAL_GPU_PA_LIMIT  (UINT64_C(1)<<36)
enum {
    CORAL_GPU_TABLES=CORAL_GPU_VA_BYTES>>21,        // One per 2 MiB
    CORAL_GPU_HOLES=1024
};

// Stage 1 descriptors. Attribute 0 is Normal non-cacheable, as the SMMU
// here cannot snoop the CPU. Without USER only the GMU's own code reaches it.
enum {
    CORAL_PTE_TABLE=3, CORAL_PTE_PAGE=3, CORAL_PTE_USER=1<<6, CORAL_PTE_READONLY=1<<7,
    CORAL_PTE_SHARED=2<<8, CORAL_PTE_USED=1<<10,
    CORAL_PTE_KEPT=3<<2,            // Attribute 3: the same for the CPU, and kept in the system cache before the RAM
    CORAL_PTE_BUFFER=CORAL_PTE_PAGE|CORAL_PTE_USER|CORAL_PTE_SHARED|CORAL_PTE_USED
};

struct coral_gpu_space {
    volatile uint64_t *table;       // CORAL_GPU_TABLES tables of 512 entries, contiguous
    uint64_t physical,attribute;    // CORAL_PTE_KEPT or 0, for every buffer
    void (*clean)(const volatile void *start,uint64_t bytes);
    uint64_t dirty_low,dirty_high;  // Entries written since the last commit
    struct { uint64_t start,bytes; } hole[CORAL_GPU_HOLES];
    unsigned holes,most;
    uint64_t used,lost;
    uint32_t live,refused;
};

static inline void coral_space_init(struct coral_gpu_space *s,volatile uint64_t *table,uint64_t physical,
                                    void (*clean)(const volatile void *,uint64_t))
{
    memset(s,0,sizeof(*s));
    s->table=table;
    s->physical=physical;
    s->clean=clean;
    s->dirty_low=UINT64_MAX;
    s->hole[0].start=CORAL_GPU_VA;
    s->hole[0].bytes=CORAL_GPU_VA_BYTES;
    s->holes=s->most=1;
}

// One unmapped granule follows every buffer. Running off the end is then an
// SMMU fault with an address, not silent damage to the next buffer.
static inline uint64_t coral_space_span(uint64_t bytes)
{
    if (!bytes || bytes>CORAL_GPU_VA_BYTES) return 0;
    return ((bytes+CORAL_GPU_GRANULE-1)&~(CORAL_GPU_GRANULE-1))+CORAL_GPU_GRANULE;
}

static inline uint64_t coral_space_take(struct coral_gpu_space *s,uint64_t bytes)
{
    uint64_t span=coral_space_span(bytes);
    for (unsigned i=0;span && i<s->holes;i++) {
        if (s->hole[i].bytes<span) continue;
        uint64_t address=s->hole[i].start;
        s->hole[i].start+=span;
        s->hole[i].bytes-=span;
        if (!s->hole[i].bytes) {
            --s->holes;
            memmove(&s->hole[i],&s->hole[i+1],(s->holes-i)*sizeof(s->hole[0]));
        }
        s->used+=span;
        s->live++;
        return address;
    }
    s->refused++;
    return 0;
}

// False for a range that is not entirely in use. The list stays as it was.
static inline bool coral_space_give(struct coral_gpu_space *s,uint64_t address,uint64_t bytes)
{
    uint64_t span=coral_space_span(bytes);
    unsigned at=0;
    if (!span || address%CORAL_GPU_GRANULE || address<CORAL_GPU_VA ||
        address-CORAL_GPU_VA>CORAL_GPU_VA_BYTES-span || span>s->used) return false;
    while (at<s->holes && s->hole[at].start<address) ++at;
    if ((at && s->hole[at-1].start+s->hole[at-1].bytes>address) ||
        (at<s->holes && address+span>s->hole[at].start)) return false;
    bool below=at && s->hole[at-1].start+s->hole[at-1].bytes==address;
    bool above=at<s->holes && address+span==s->hole[at].start;
    if (below) {
        s->hole[at-1].bytes+=span;
        if (above) {
            s->hole[at-1].bytes+=s->hole[at].bytes;
            --s->holes;
            memmove(&s->hole[at],&s->hole[at+1],(s->holes-at)*sizeof(s->hole[0]));
        }
    } else if (above) {
        s->hole[at].start=address;
        s->hole[at].bytes+=span;
    } else if (s->holes<CORAL_GPU_HOLES) {
        memmove(&s->hole[at+1],&s->hole[at],(s->holes-at)*sizeof(s->hole[0]));
        s->hole[at].start=address;
        s->hole[at].bytes=span;
        ++s->holes;
    } else s->lost+=span;   // Forgotten rather than handed out twice
    s->used-=span;
    s->live--;
    if (s->holes>s->most) s->most=s->holes;
    return true;
}

// One 4 KiB page. A zero entry removes the mapping.
static inline bool coral_space_set(struct coral_gpu_space *s,uint64_t address,uint64_t entry)
{
    if (address&4095 || address<CORAL_GPU_VA || address-CORAL_GPU_VA>=CORAL_GPU_VA_BYTES) return false;
    uint64_t at=(address-CORAL_GPU_VA)>>12;
    s->table[at]=entry;
    if (at<s->dirty_low) s->dirty_low=at;
    if (at+1>s->dirty_high) s->dirty_high=at+1;
    return true;
}

static inline bool coral_space_map(struct coral_gpu_space *s,uint64_t address,uint64_t physical,bool readonly)
{
    if (!physical || physical&4095 || physical>=CORAL_GPU_PA_LIMIT) return false;
    return coral_space_set(s,address,physical|CORAL_PTE_BUFFER|s->attribute|(readonly ? CORAL_PTE_READONLY : 0));
}

// The walker reads memory, not this processor's cache.
static inline void coral_space_commit(struct coral_gpu_space *s)
{
    if (s->dirty_low<s->dirty_high)
        s->clean(s->table+s->dirty_low,(s->dirty_high-s->dirty_low)*sizeof(uint64_t));
    s->dirty_low=UINT64_MAX;
    s->dirty_high=0;
}

static inline uint64_t coral_space_largest(const struct coral_gpu_space *s)
{
    uint64_t most=0;
    for (unsigned i=0;i<s->holes;i++) if (s->hole[i].bytes>most) most=s->hole[i].bytes;
    return most;
}
