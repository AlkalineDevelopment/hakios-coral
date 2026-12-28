// SPDX-License-Identifier: MIT
#pragma once
// Standard UFSHCI registers. Offset units are bytes.
enum {
    HC_CAP=0x00, HC_VER=0x08, HC_HCE=0x34, HC_HCS=0x30, HC_LIST=0x50,
    HC_LIST_HI=0x54, HC_RUN=0x60, HC_DB=0x58, HC_TM_RUN=0x80, HC_TM_DB=0x78,
};
