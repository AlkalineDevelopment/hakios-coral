// SPDX-License-Identifier: MIT
// Whether a processor may let a load overtake older stores whose address is not known
// yet. Without that every load waits for them, in every program. It is a guard against
// one speculation leak (CVE-2018-3639). Apple's kernel gives programs the fast way on its
// own chips and lets one that runs foreign code ask for the slow one; Linux does the same.
// There are two switches. Newer cores have a bit in the program status, which the kernel
// has to set (patches/0088). Older ones have the firmware do it, which starts out slow:
// Arm DEN0028, SMCCC_ARCH_WORKAROUND_2, asked for on each processor. On this phone it made
// no difference that could be measured: 144 ns a round held back, 137 released (run 257).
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
