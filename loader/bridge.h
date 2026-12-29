// SPDX-License-Identifier: MIT
#pragma once
#include "layout.h"
#include "profile.h"
// Public interfaces from the exact HakiOS checkout that built the kernel.
#include <conventions.h>
#include <xnu.h>

#define TREE_ROOM 0x10000u
#define SEED_SIZE 256u
#define MAX_SEGMENTS 32u
#define RAM_SIZE (CORAL_XNU_BYTES - PANIC_LOG_RESERVE)
#define USABLE_FLOOR 0x10000000u

_Static_assert(sizeof(struct boot_args) == 1152, "unexpected boot args size");
_Static_assert(offsetof(struct boot_args, commandLine) == 108, "command line offset");
_Static_assert(offsetof(struct boot_args, bootFlags) == 1136, "flags offset");
_Static_assert(offsetof(struct boot_args, memSizeActual) == 1144, "memory size offset");
_Static_assert(BOOT_LINE_LENGTH == 1024 && PAGE_SIZE_MAX == 0x4000, "XNU ABI");
_Static_assert(CORAL_XNU_BASE % BASE_ALIGN == 0, "kernel RAM alignment");
_Static_assert(CORAL_XNU_BYTES % BASE_ALIGN == 0 && CORAL_XNU_BASE == CORAL_HI &&
               CORAL_XNU_BYTES == CORAL_HI_END-CORAL_HI, "guarded kernel window");
_Static_assert(PANIC_LOG_RESERVE == (1ULL<<20), "user memory accounting");
_Static_assert(sizeof(struct payload_entry) == 24 && sizeof(struct payload_header) == 8, "XNUP ABI");
_Static_assert(sizeof(struct segment_command_64) == 72, "Mach-O ABI");

struct segment {
    uint64_t offset, file, filesz, memsz;
    bool executable;
};

// All destinations are bounded offsets into a single physically contiguous bank.
struct plan {
    const uint8_t *kernel, *ramdisk, *seed, *page_flags;
    size_t kernel_size, ramdisk_size;
    struct segment seg[MAX_SEGMENTS];
    unsigned count;
    uint64_t entry, rd, rd_span, tree, args, top;
    bool tsens, gauge, digitizer, osm, skin, fcc, lmh;
    uint32_t ufs_dma;
    uint32_t gpu;           // 0x1000 and the mask of tree differences, 0 if not compared
};

bool plan_payload(const uint8_t *bytes, size_t len, struct plan *out);
bool materialize(uint8_t *base, const struct plan *p, uint64_t clock, uint32_t mpidr);
