// SPDX-License-Identifier: MIT
// The last cache before the RAM: 3 MiB in four banks, for every part of the chip. Each
// part keeps something there only while its slice is on. The GPU has had its two for long
// (coral_gpu_core.h). The processors' was never switched on, so what their own caches did
// not hold came from the RAM. Android's kernel switches it on at every start. The numbers
// are those of Linux's llcc-qcom.c for SM8150, the same as in Google's kernel for this
// phone: slice 1, up to 3072 KiB, priority 1, never more, any of the twelve ways.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define CORAL_CACHE_FIRST 0x09600000u           // All banks at once
#define CORAL_CACHE_BANK 0x09200000u            // The first by itself
#define CORAL_CACHE_SPAN 0x34000u
enum { CORAL_CACHE_SLICE=1, CORAL_CACHE_KIB=3072, CORAL_CACHE_BANKS=4,
       CORAL_CACHE_WAYS=0x21000+8*CORAL_CACHE_SLICE, CORAL_CACHE_SIZE=CORAL_CACHE_WAYS+4,
       CORAL_CACHE_ASK=CORAL_CACHE_SLICE*0x1000, CORAL_CACHE_STATE=CORAL_CACHE_ASK+4,
       CORAL_CACHE_NONE=0x21f00,                // A bit a slice: may take no room
       CORAL_CACHE_VERSION=0x30000, CORAL_CACHE_COUNT=0x3000c,
       CORAL_CACHE_WANT=(CORAL_CACHE_KIB*1024/CORAL_CACHE_BANKS/64)<<16|1<<4|1<<3 };

struct coral_cache {
    volatile uint32_t *base;
    uint32_t version;
};

// Only the block this was written for: four banks, and a version whose registers are these.
static inline bool coral_cache_init(struct coral_cache *c,volatile uint32_t *all,const volatile uint32_t *bank)
{
    *c=(struct coral_cache){0};
    if (!all || !bank) return false;
    c->version=all[CORAL_CACHE_VERSION/4];
    if (!c->version || c->version>=0x04010000 || bank[CORAL_CACHE_COUNT/4]>>28!=CORAL_CACHE_BANKS) return false;
    c->base=all;
    return true;
}
static inline bool coral_cache_is_on(const struct coral_cache *c)
{
    return c->base && (c->base[CORAL_CACHE_STATE/4]&1);
}
// True if the slice is as asked. The hardware writes back what a slice still holds
// before it says that it is off.
static inline bool coral_cache_turn(struct coral_cache *c,bool on,void (*pause)(void))
{
    if (!c->base) return false;
    if (coral_cache_is_on(c)==on) return true;
    if (on) {
        c->base[CORAL_CACHE_SIZE/4]=CORAL_CACHE_WANT;
        c->base[CORAL_CACHE_WAYS/4]=0xfffu<<16;
        c->base[CORAL_CACHE_NONE/4]=c->base[CORAL_CACHE_NONE/4]&~(1u<<CORAL_CACHE_SLICE);
    }
    uint32_t what=on ? 2 : 4;
    c->base[CORAL_CACHE_ASK/4]=what|1;
    c->base[CORAL_CACHE_ASK/4]=what;
    for (unsigned i=0;i<1000;i++) {
        if ((c->base[CORAL_CACHE_STATE/4]&3)==(on ? 1u : 2u)) return true;
        pause();
    }
    return false;
}

// One line of 4 MiB after the other, in an order no prefetcher follows: more than the
// processors' shared cache holds.
enum { CORAL_CACHE_LINES=65536 };
static inline unsigned coral_cache_next(unsigned line) { return (line*4005+3301)%CORAL_CACHE_LINES; }
static inline unsigned coral_cache_walk(const volatile uint32_t *lines,unsigned at,unsigned n)
{
    while (n--) at=lines[at*16];
    return at;
}
