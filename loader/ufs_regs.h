// SPDX-License-Identifier: MIT
#pragma once
// Slot zero is reserved for the single-request startup checks. Queue
// slots 1..31 each need one command page and 64 KiB of inbound data.
// A trailing page covers the last guard and rounds to 16 KiB alignment.
#define CORAL_QMAX 31u
#define CORAL_QSTRIDE (17u * 4096u)
#define CORAL_DSU_POOL (CORAL_QMAX * CORAL_QSTRIDE + 4096u)
// Standard UFSHCI registers. Offset units are bytes.
enum {
    HC_IS=0x20,
    HC_CAP=0x00, HC_VER=0x08, HC_HCE=0x34, HC_HCS=0x30, HC_LIST=0x50,
    HC_LIST_HI=0x54, HC_RUN=0x60, HC_DB=0x58, HC_TM_RUN=0x80, HC_TM_DB=0x78,
};
