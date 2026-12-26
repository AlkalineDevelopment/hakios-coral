// SPDX-License-Identifier: MIT
// Standalone Darwin user-mode memory and dispatch test. Uses the bsdthread ABI
// documented in the pinned HakiOS tools/qemu-init/threads.c.
#include <init.h>
#include "load.h"

#define STACK_BYTES 65536u
#define WORDS_PER_PAGE (PAGE_BYTES / sizeof(uint64_t))
#define BYTES ((uint64_t)WORKING_MIB<<20)
#define PAGES_PER_THREAD (PATTERN_PAGES / WORKER_COUNT)

_Static_assert(PATTERN_PAGES==131072 && WORKING_MIB==2048, "workload size");
_Static_assert(PATTERN_PAGES%WORKER_COUNT==0, "worker split");
struct load_result load_result;
static uint8_t stacks[WORKER_COUNT][STACK_BYTES] __attribute__((aligned(16)));
static uint8_t local[WORKER_COUNT][4096] __attribute__((aligned(16)));
static volatile uint64_t *pages;
static uint32_t issued, waiting, written, completed, phase;
struct counts { uint32_t cpus, bad; };
static struct counts tally[WORKER_COUNT];

extern void worker_start(void);
__asm__(".globl _worker_start\n"
        "_worker_start:\n"
        "mov x19, x1\n"             // terminate with our own thread port
        "mov x0, x3\n"
        "blr x2\n"
        "mov x2, x19\n"
        "mov x0, xzr\n"
        "mov x1, xzr\n"
        "mov x3, xzr\n"
        "mov x16, #361\n"
        "svc #0x80\n"
        "brk #1\n");

static unsigned cpu_bit(void)
{
    // XNU osfmk/arm64/machine_machdep.h, MACHDEP_TPIDR_CPUNUM_MASK.
    uint64_t v;
    __asm__ volatile("mrs %0, tpidr_el0" : "=r"(v) :: "memory");
    unsigned cpu=v&0xfff;
    return cpu<8 ? 1u<<cpu : 0x100;
}

static bool released(unsigned stage)
{
    for (;;) {
        unsigned v=__atomic_load_n(&phase,__ATOMIC_ACQUIRE);
        if (v>=stage) return v==stage;
        sleep_us(1000);
    }
}

static void exercise(void *unused)
{
    (void)unused;
    uint32_t id=__atomic_fetch_add(&issued,1,__ATOMIC_RELAXED);
    if (id>=WORKER_COUNT) return;
    uint32_t seen=0, bad=0;
    __atomic_fetch_add(&waiting,1,__ATOMIC_ACQ_REL);
    if (!released(1)) return;
    for (unsigned pass=0; pass<2; ++pass) {
        for (unsigned i=0; i<PAGES_PER_THREAD; ++i) {
            // Each worker owns disjoint pages. Read through a different worker
            // in reverse order only after every last store is published.
            unsigned owner=pass ? (id+1)%WORKER_COUNT : id;
            unsigned page=owner*PAGES_PER_THREAD + (pass ? PAGES_PER_THREAD-1-i : i);
            volatile uint64_t *dst=pages+(size_t)page*WORDS_PER_PAGE;
            uint64_t tag=UINT64_C(0x39d77a12a53c1100) ^ ((uint64_t)page<<32);
            seen|=cpu_bit();
            if (!pass) {
                for (unsigned j=0; j<WORDS_PER_PAGE; ++j) dst[j]=tag+j;
            } else {
                bool error=false;
                for (unsigned j=0; j<WORDS_PER_PAGE; ++j) error|=dst[j]!=(tag+j);
                bad+=error;
            }
        }
        if (!pass) {
            __atomic_fetch_add(&written,1,__ATOMIC_ACQ_REL);
            if (!released(2)) return;
        }
    }
    tally[id]=(struct counts){seen,bad};
    __atomic_fetch_add(&completed,1,__ATOMIC_ACQ_REL);
}

static bool all(uint32_t *count, unsigned steps)
{
    for (unsigned i=0; i<steps; ++i) {
        if (__atomic_load_n(count,__ATOMIC_ACQUIRE)==WORKER_COUNT) return true;
        sleep_us(2000);
    }
    return false;
}

static bool abort_load(uint32_t error)
{
    load_result.error=error;
    __atomic_store_n(&phase,3,__ATOMIC_RELEASE);
    // On a timeout a worker could still be active. Keep the mapping until reset.
    return false;
}

bool run_load(void)
{
    if (syscall6(366,(long)worker_start,0,0,0,0,0)<0) return abort_load(1);
    long map=syscall6(197,0,BYTES,3,0x1002,-1,0); // private anonymous, read/write
    if (map<=0 || (map&(PAGE_BYTES-1))) return abort_load(2);
    pages=(volatile uint64_t *)map;
    say("CORAL LOAD allocated 2048 MiB\n");
    for (unsigned i=0; i<WORKER_COUNT; ++i) {
        if (syscall6(360,(long)exercise,0,(long)(stacks[i]+STACK_BYTES),
                     (long)local[i],0x01000000,0)<0) return abort_load(3);
    }
    if (!all(&waiting,1500)) return abort_load(4);
    int64_t start=now_us();
    __atomic_store_n(&phase,1,__ATOMIC_RELEASE);
    if (!all(&written,10000)) return abort_load(5);
    say("CORAL LOAD all pages written\n");
    __atomic_store_n(&phase,2,__ATOMIC_RELEASE);
    if (!all(&completed,10000)) return abort_load(6);
    say("CORAL LOAD elapsed ms="); say_number((now_us()-start)/1000); say("\n");
    for (unsigned i=0; i<WORKER_COUNT; ++i) {
        say("CORAL worker="); say_number(i); say(" cpus="); say_number(tally[i].cpus); say("\n");
        load_result.workers++;
        load_result.pages+=PAGES_PER_THREAD;
        load_result.observed|=tally[i].cpus;
        load_result.mismatches+=tally[i].bad;
    }
    if (syscall6(73,map,BYTES,0,0,0,0)!=0) return abort_load(7);
    if (load_result.mismatches) return abort_load(8);
    if (load_result.observed!=((1u<<WORKER_COUNT)-1)) return abort_load(9);
    return true;
}
