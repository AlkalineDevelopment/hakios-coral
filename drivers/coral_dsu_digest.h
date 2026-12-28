// SPDX-License-Identifier: MIT
// Choose a provider only for full DSU data groups. The kernel-wide
// provider, signed metadata and pinned expected digests never change.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef KERNEL
#include <sys/systm.h>
#else
#include <string.h>
#endif

static inline uint32_t coral_sha2_flag(unsigned cpu,uint64_t isar0)
{
    unsigned feature=(unsigned)(isar0>>12)&15;
    return cpu<8 && (feature==1 || feature==2) ? 1u<<cpu : 1u<<31;
}

#define CORAL_SHA2_CROSSCHECKS 4u
struct coral_digest_choice {
    unsigned checks;
    bool enabled;
};

typedef void (*coral_digest_fn)(const uint8_t *,size_t,uint8_t [32]);

// Called under the storage lock. A failed comparison always rejects the
// read, even during provider selection. Never retry a mismatch as a hit.
static inline bool coral_group_digest(struct coral_digest_choice *choice,uint32_t cpus,
    const uint8_t *data,size_t bytes,const uint8_t expected[32],
    coral_digest_fn standard,coral_digest_fn arm)
{
    bool use=choice->enabled && cpus==0xff && bytes==65536;
    unsigned checked=__atomic_load_n(&choice->checks,__ATOMIC_RELAXED);
    uint8_t out[32];
    if (!use || checked<CORAL_SHA2_CROSSCHECKS) {
        standard(data,bytes,out);
        if (memcmp(out,expected,sizeof(out))) return false;
        if (!use) return true;
    }
    arm(data,bytes,out);
    if (memcmp(out,expected,sizeof(out))) return false;
    if (checked<CORAL_SHA2_CROSSCHECKS)
        __atomic_store_n(&choice->checks,checked+1,__ATOMIC_RELEASE);
    return true;
}
