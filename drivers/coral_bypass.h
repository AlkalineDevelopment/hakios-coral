// SPDX-License-Identifier: MIT
// Whether a processor may let a load overtake older stores whose address is not known
// yet. Without that every load waits for them, in every program. It is a guard against
// one speculation leak (CVE-2018-3639). Apple's kernel gives programs the fast way on its
// own chips and lets one that runs foreign code ask for the slow one; Linux does the same.
// There are two switches. Newer cores have a bit in the program status, which the kernel
// has to set (patches/0088). Older ones have the firmware do it, which starts out slow:
// Arm DEN0028, SMCCC_ARCH_WORKAROUND_2, asked for on each processor.
#pragma once
#include <stdint.h>

enum coral_bypass { BYPASS_UNKNOWN, BYPASS_BIT, BYPASS_SAFE, BYPASS_RELEASED, BYPASS_NOT_SAID };
enum { PSCI_FEATURES_CALL=0x8400000a, SMCCC_VERSION_CALL=0x80000000, SMCCC_FEATURES_CALL=0x80000001,
       SMCCC_WORKAROUND_2=0x80007fff };

typedef int32_t (*coral_firmware)(uint32_t function,uint32_t argument);
static inline enum coral_bypass coral_bypass_allow(uint64_t pfr1,coral_firmware ask)
{
    if (pfr1>>4&15) return BYPASS_BIT;                      // ID_AA64PFR1_EL1.SSBS
    if (ask(PSCI_FEATURES_CALL,SMCCC_VERSION_CALL)<0 || ask(SMCCC_VERSION_CALL,0)<0x10001) return BYPASS_UNKNOWN;
    int32_t needed=ask(SMCCC_FEATURES_CALL,SMCCC_WORKAROUND_2);
    if (needed<0) return BYPASS_NOT_SAID;
    if (needed) return BYPASS_SAFE;                         // This processor does not have the leak, and no switch
    (void)ask(SMCCC_WORKAROUND_2,0);
    return BYPASS_RELEASED;
}

// What it is worth, and whether it is so. Every round a store goes to an address that has
// to be fetched from the shared cache first, some 30 ns, and twelve loads follow that have
// nothing to do with it, each needing the one before. Held back they start when the
// address is there, otherwise they are done by then. `far` is coral_l3_chain()'s megabyte.
enum { BYPASS_ROUNDS=4096, BYPASS_LOADS=12, BYPASS_NEAR=64 };
static inline void coral_bypass_near(volatile uint32_t near[BYPASS_NEAR])
{
    for (unsigned i=0;i<BYPASS_NEAR;i++) near[i]=(i*5+1)%BYPASS_NEAR;
}
static inline unsigned coral_bypass_rounds(const volatile uint32_t *far,const volatile uint32_t near[BYPASS_NEAR],
                                           volatile uint32_t sink[16],unsigned *at)
{
    unsigned n=0,from=*at;
    for (unsigned i=0;i<BYPASS_ROUNDS;i++) {
        from=far[from*16];
        sink[from%16]=i;
        for (unsigned k=0;k<BYPASS_LOADS;k++) n=near[n];
    }
    *at=from;
    return n;
}
