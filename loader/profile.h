// SPDX-License-Identifier: MIT
#pragma once
// The XNU profile must fit the physical FDT and both 6 GiB VM address spaces.
// Leave 256 MiB above it in the smaller of the three mappings for guard tests.
#define CORAL_XNU_MIB 2816
#ifndef __ASSEMBLER__
#define CORAL_XNU_BYTES (CORAL_XNU_MIB * 1048576ULL)
#endif
