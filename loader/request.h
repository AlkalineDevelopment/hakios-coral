// SPDX-License-Identifier: MIT
#pragma once
#include "gpt.h"

struct trd {
    uint32_t control, reserved, status, reserved2;
    uint32_t ucd_lo, ucd_hi, response, prdt;
};
struct ucd {
    uint8_t command[512], response[512];
    uint32_t data_lo, data_hi, reserved, last_byte;
};
_Static_assert(sizeof(struct trd)==32 && sizeof(struct ucd)==1040, "UFS DMA layout");
_Static_assert(offsetof(struct ucd, data_lo) == 1024, "UFS PRDT offset");

// Steps 0 and 1 are TEST UNIT READY and READ CAPACITY(10).
#if defined(CORAL_UFS_DRIVER) && CORAL_UFS_DRIVER
#include "coral_ufs_report.h"
// XNU reads the first two metadata blocks and may address only the
// final five blocks after confirming this exact Pixel capacity.
#define LAST_STEP 8u
#else
// Steps 2 through 6 can only read one 4 KiB block each (LBA 1 through 5).
#define LAST_STEP (2u + GPT_PAGES)
#endif
bool prepare_request(struct trd *tr, struct ucd *uc, unsigned step, uintptr_t cmd, uintptr_t data);
bool permitted(const volatile struct trd *tr, const volatile struct ucd *uc,
               unsigned step, uintptr_t cmd, uintptr_t data);
#define UNIT_ATTENTION 0x306u
uint32_t completion(const struct trd *tr, const struct ucd *uc, unsigned step);
#if defined(CORAL_DSU) && CORAL_DSU
uint32_t coral_slot_completion(const struct trd *tr,const struct ucd *uc,unsigned slot);
#endif
