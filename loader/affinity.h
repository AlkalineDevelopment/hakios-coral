// SPDX-License-Identifier: MIT
// Read-only PSCI queries. The boot CPU must be Aff1:Aff0 = 0:0.
#pragma once
#include <stdbool.h>
#include <stdint.h>

struct affinity {
    uint32_t version, on, off, pending, missing;
};

static inline uint32_t psci_query(uint32_t function, uint32_t arg)
{
    register uint64_t x0 __asm__("x0")=function;
    register uint64_t x1 __asm__("x1")=arg;
    register uint64_t x2 __asm__("x2")=0;
    register uint64_t x3 __asm__("x3")=0;
#ifdef CORAL_VIRT
    __asm__ volatile("hvc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3) :: "memory");
#else
    __asm__ volatile("smc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3) :: "memory");
#endif
    return (uint32_t)x0;
}

static inline bool affinity_map(struct affinity *a, unsigned cores)
{
    *a=(struct affinity){0};
    if (cores<1 || cores>8) return false;
    a->version=psci_query(0x84000000,0); // PSCI_VERSION
    if (a->version<2 || a->version>0x1ffff) return false;
    for (unsigned i=0; i<cores; ++i) {
#ifdef CORAL_VIRT
        unsigned mpidr=i;
#else
        unsigned mpidr=i<<8;
#endif
        uint32_t v=psci_query(0xc4000004,mpidr); // AFFINITY_INFO, level zero
        if (v==0) a->on|=1u<<i;
        else if (v==1) a->off|=1u<<i;
        else if (v==2) a->pending|=1u<<i;
        else a->missing|=1u<<i;
    }
    return a->on==1 && a->off==(1u<<cores)-2;
}
