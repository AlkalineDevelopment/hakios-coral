// SPDX-License-Identifier: APSL-2.0
// The large cache is optional. The staging slots always remain usable.
#pragma once
#include <kern/kalloc.h>
#include <kern/thread_call.h>
#include <mach/vm_param.h>
extern uint32_t memorystatus_available_pages;
static uint8_t *dsu_slabs[DSU_SLABS];
static unsigned dsu_capacity=4;

static unsigned dsu_available_mib(void)
{
    return ((uint64_t)__atomic_load_n(&memorystatus_available_pages,__ATOMIC_RELAXED)*PAGE_SIZE)>>20;
}

static void dsu_release_slabs(void)
{
    for (unsigned i=0;i<DSU_SLABS;i++) {
        if (dsu_slabs[i]) kfree_data(dsu_slabs[i],DSU_SLAB_BYTES);
        dsu_slabs[i]=NULL;
    }
}

static unsigned dsu_alloc_slabs(void)
{
    if (dsu_available_mib()<2048) return 11;
    for (unsigned i=0;i<DSU_SLABS;i++) {
        if (dsu_available_mib()<1024) return 12;
        dsu_slabs[i]=kalloc_data(DSU_SLAB_BYTES,Z_WAITOK|Z_ZERO);
        if (!dsu_slabs[i]) return 13;
    }
    return 0;
}

#ifndef CORAL_BENCH
static thread_call_t dsu_reclaim;

// The cache is for the start, where it saved a seventh of the time in reads.
// iOS keeps the files it reads itself, so from then on the GiB is better off
// with the programs. The first start of a new Data volume keeps it longer.
#ifdef CORAL_DATA_INIT
enum { DSU_CACHE_SECONDS=600 };
#else
enum { DSU_CACHE_SECONDS=100 };
#endif
static bool dsu_cache_over(void)
{
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
    return dsu_available_mib()<768 || ns/NSEC_PER_SEC>=DSU_CACHE_SECONDS;
}

static void dsu_low_memory(__unused thread_call_param_t a,__unused thread_call_param_t b)
{
    // The controller never targets these buffers. Every caller has copied
    // its bytes before it gives up the disk mutex. Rebuild even the staging
    // pointers under that mutex, then release memory outside it, once.
    lck_mtx_lock(&coral_storage_lock);
    bool detach=dsu_wide && dsu_cache_over();
    if (detach) {
        dsu_select_cache(NULL);
        memset(dsu_probe.pending,0,sizeof(dsu_probe.pending));
        __atomic_store_n(&dsu_capacity,4,__ATOMIC_RELEASE);
    }
    lck_mtx_unlock(&coral_storage_lock);
    if (!detach) return;
    dsu_release_slabs();
    printf("CORAL DSU cache given back, %u MB available\n",dsu_available_mib());
}

void coral_cache_pressure(void);
void coral_cache_pressure(void)
{
    if (__atomic_load_n(&dsu_capacity,__ATOMIC_ACQUIRE)==1024 && dsu_cache_over())
        thread_call_enter(dsu_reclaim);
}
#endif
