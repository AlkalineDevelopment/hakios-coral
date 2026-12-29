// SPDX-License-Identifier: MIT
// GPU buffers in RAM that iOS does not manage. iOS owns one unbroken bank from
// 3 GiB up. Below it lie 330 MiB between the firmware's regions that nothing
// used (coral_gpu.h, docs/memory.md). Every buffer put there is as much more
// memory for iOS's programs. The bookkeeping only, tested on the host.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "coral_gpu.h"

enum { CORAL_POOL_PAGE=16384, CORAL_POOL_BLOCK=0x200000, CORAL_POOL_BANKS=2, CORAL_POOL_PAGES=(256+74)*64,
       CORAL_POOL_LARGE=64 };       // From 1 MiB up a buffer is placed from the front
struct coral_pool { uint32_t used[CORAL_POOL_PAGES/32]; unsigned taken,most; };

static inline unsigned coral_pool_bank_pages(unsigned bank)
{
    return (unsigned)((coral_gpu_pool[bank].end-coral_gpu_pool[bank].start)/CORAL_POOL_PAGE);
}
static inline bool coral_pool_used(const struct coral_pool *p,unsigned i) { return p->used[i/32]>>(i%32)&1; }
static inline void coral_pool_mark(struct coral_pool *p,unsigned first,unsigned pages,bool used)
{
    for (unsigned i=first;i<first+pages;i++) {
        if (used) p->used[i/32]|=1u<<(i%32);
        else p->used[i/32]&=~(1u<<(i%32));
    }
}
static inline uint64_t coral_pool_address(unsigned page)
{
    unsigned bank=0;
    while (page>=coral_pool_bank_pages(bank)) page-=coral_pool_bank_pages(bank++);
    return coral_gpu_pool[bank].start+(uint64_t)page*CORAL_POOL_PAGE;
}
// The page of an address, or CORAL_POOL_PAGES when it is not the pool's.
static inline unsigned coral_pool_page(uint64_t address)
{
    unsigned first=0;
    for (unsigned b=0;b<CORAL_POOL_BANKS;first+=coral_pool_bank_pages(b++))
        if (address>=coral_gpu_pool[b].start && address<coral_gpu_pool[b].end)
            return first+(unsigned)((address-coral_gpu_pool[b].start)/CORAL_POOL_PAGE);
    return CORAL_POOL_PAGES;
}

// One unbroken run, 0 when there is none. Large ones from the front and small
// ones from the back, so that small ones do not break up the room.
static inline uint64_t coral_pool_take(struct coral_pool *p,uint64_t bytes)
{
    if (!bytes || bytes%CORAL_POOL_PAGE || bytes>coral_gpu_pool[0].end-coral_gpu_pool[0].start) return 0;
    unsigned want=(unsigned)(bytes/CORAL_POOL_PAGE);
    bool back=want<CORAL_POOL_LARGE;
    for (unsigned n=0,first=back ? CORAL_POOL_PAGES : 0;n<CORAL_POOL_BANKS;n++) {
        unsigned bank=back ? CORAL_POOL_BANKS-1-n : n,pages=coral_pool_bank_pages(bank),run=0;
        if (back) first-=pages;
        for (unsigned i=0;i<pages;i++) {
            unsigned at=first+(back ? pages-1-i : i);
            run=coral_pool_used(p,at) ? 0 : run+1;
            if (run<want) continue;
            if (!back) at-=want-1;
            coral_pool_mark(p,at,want,true);
            p->taken+=want;
            if (p->taken>p->most) p->most=p->taken;
            return coral_pool_address(at);
        }
        if (!back) first+=pages;
    }
    return 0;
}
static inline bool coral_pool_give(struct coral_pool *p,uint64_t address,uint64_t bytes)
{
    unsigned at=coral_pool_page(address),pages=(unsigned)(bytes/CORAL_POOL_PAGE);
    if (at==CORAL_POOL_PAGES || address%CORAL_POOL_PAGE || !pages || pages>CORAL_POOL_PAGES-at) return false;
    for (unsigned i=at;i<at+pages;i++) if (!coral_pool_used(p,i)) return false;
    coral_pool_mark(p,at,pages,false);
    p->taken-=pages;
    return true;
}
