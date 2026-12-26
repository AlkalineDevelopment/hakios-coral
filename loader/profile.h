// SPDX-License-Identifier: MIT
#pragma once
// Run 25 verified the complete upper bank. Recheck the live map on every boot.
#define CORAL_XNU_BASE 0xc0000000
#define CORAL_XNU_MIB 5120
#ifndef CORAL_CORES
#define CORAL_CORES 1
#endif
#if CORAL_CORES != 1 && CORAL_CORES != 2 && CORAL_CORES != 4 && CORAL_CORES != 8
#error "Unsupported number of cores"
#endif
#ifndef __ASSEMBLER__
#define CORAL_XNU_BYTES (CORAL_XNU_MIB * 1048576ULL)
#endif
