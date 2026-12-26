// SPDX-License-Identifier: MIT
#include "profile.h"
.global xnu_window_mib
.set xnu_window_mib, CORAL_XNU_MIB
.section .payload,"a"
.global payload_start
payload_start:
.incbin "payload.bin"
