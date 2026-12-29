// SPDX-License-Identifier: MIT
// Sizes in 4 KiB pages of the two DSU allocations. The defaults are the disk
// as Apple ships it and the first 2 GiB Data volume. lab/ramkernel.sh names
// the sizes of a disk made by tools/rebuild_disk.py.
#pragma once
#ifdef KERNEL
#include "coral_ufs_profile.h"
#endif
#ifndef CORAL_ROOT_PAGES
#define CORAL_ROOT_PAGES 2263552u
#endif
#ifndef CORAL_VAR_PAGES
#define CORAL_VAR_PAGES 524288u
#endif
#define CORAL_OS_PAGES 1508352u
#define CORAL_APP_PAGES 4096u
#define DSU_PAGES (CORAL_ROOT_PAGES+CORAL_OS_PAGES+CORAL_APP_PAGES)
_Static_assert(!(CORAL_ROOT_PAGES%16) && CORAL_ROOT_PAGES>=2263552u && !(CORAL_VAR_PAGES%16),"iOS disk sizes");
