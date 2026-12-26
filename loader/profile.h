// SPDX-License-Identifier: MIT
#pragma once
// The contiguous upper bank ends at 0x200000000 on the test phone.
// Every boot must validate the entire requested range against the live FDT.
#define CORAL_XNU_MIB 4096
#ifndef CORAL_CORES
#define CORAL_CORES 1
#endif
#if CORAL_CORES != 1 && CORAL_CORES != 2 && CORAL_CORES != 4 && CORAL_CORES != 8
#error "Unsupported number of cores"
#endif
#ifndef __ASSEMBLER__
#define CORAL_XNU_BYTES (CORAL_XNU_MIB * 1048576ULL)
#endif
