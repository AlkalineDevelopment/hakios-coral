// SPDX-License-Identifier: MIT
#pragma once
// The XNU profile must fit the physical FDT and both 6 GiB VM address spaces.
// Leave 256 MiB above it in the smaller of the three mappings for guard tests.
#define CORAL_XNU_MIB 2816
#ifndef CORAL_CORES
#define CORAL_CORES 1
#endif
#if CORAL_CORES != 1 && CORAL_CORES != 2 && CORAL_CORES != 4 && CORAL_CORES != 8
#error "Unsupported number of cores"
#endif
#ifndef __ASSEMBLER__
#define CORAL_XNU_BYTES (CORAL_XNU_MIB * 1048576ULL)
#endif
