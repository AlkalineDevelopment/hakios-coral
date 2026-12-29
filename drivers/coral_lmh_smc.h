// SPDX-License-Identifier: APSL-2.0
// The initialization thread transfers sole ownership to the clock worker.
#pragma once
#include <vm/pmap.h>
#include "cache.h"
#include "coral_lmh.h"

static struct coral_lmh_storage coral_lmh_mailbox;
static unsigned coral_lmh_status;
static int coral_lmh_error;
static uint32_t coral_lmh_rates,coral_lmh_thermal;
static unsigned coral_lmh_busy;
static uint64_t coral_lmh_physical;

static void coral_lmh_publish(struct coral_lmh_page *page)
{
    hakios_cache_flush((uintptr_t)page,(uintptr_t)page+128);
}

// The board's PAS helper only carries three arguments. LMH also requires
// the extended argument list in x5. Preserve the returned x6 session on
// preemption, and only retry an entire request for an explicit busy reply.
static int coral_lmh_invoke(uint32_t function,uint32_t info,uint64_t a,uint64_t b,
                            uint64_t c,uint64_t ext,uint64_t *answer)
{
    for (;;) {
        register uint64_t x0 __asm__("x0")=function;
        register uint64_t x1 __asm__("x1")=info;
        register uint64_t x2 __asm__("x2")=a;
        register uint64_t x3 __asm__("x3")=b;
        register uint64_t x4 __asm__("x4")=c;
        register uint64_t x5 __asm__("x5")=ext;
        register uint64_t x6 __asm__("x6")=0;
        unsigned resumed=0;
        do {
            if (++resumed>1024) return -1;
            __asm__ volatile("smc #0"
                : "+r"(x0),"+r"(x1),"+r"(x2),"+r"(x3),"+r"(x4),"+r"(x5),"+r"(x6)
                : : "x7","x8","x9","x10","x11","x12","x13","x14","x15","x16","x17","memory","cc");
        } while (x0==1);
        if ((int32_t)x0!=-12 || coral_lmh_busy>=67) {
            *answer=x1;
            return (int32_t)x0;
        }
        // Share the retry budget across initialization, within the stage
        // guard. The sensor thread must never block on an unbounded retry.
        ++coral_lmh_busy;
        delay_for_interval(30,NSEC_PER_MSEC);
    }
}

#if CORAL_GPU
// One TrustZone session at a time. The GPU's image takes the same lock.
static int coral_lmh_alone(uint32_t function,uint32_t info,uint64_t a,uint64_t b,
                           uint64_t c,uint64_t ext,uint64_t *answer)
{
    coral_secure_lock();
    int rc=coral_lmh_invoke(function,info,a,b,c,ext,answer);
    coral_secure_unlock();
    return rc;
}
static const struct coral_lmh_bus coral_lmh_transport={coral_lmh_alone,coral_lmh_publish};
#else
static const struct coral_lmh_bus coral_lmh_transport={coral_lmh_invoke,coral_lmh_publish};
#endif

static unsigned coral_lmh_start(void)
{
    struct coral_lmh_page *page=coral_lmh_buffer(&coral_lmh_mailbox);
    vm_offset_t va=(vm_offset_t)page;
    uint64_t physical=kvtophys(va);
    if (kvtophys(va+sizeof(*page)-1)!=physical+sizeof(*page)-1)
        return CORAL_LMH_BUFFER;
    coral_lmh_physical=physical;
    return coral_lmh_configure(&coral_lmh_transport,page,physical,true,&coral_lmh_error);
}
