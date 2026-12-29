// SPDX-License-Identifier: MIT
// The buses that this kernel uses and never asked for. They run as the bootloader
// left them, and a register behind one that stops holds its processor for good.
// The modem brings requests of its own, so ours are made before it starts and
// stay. Paths and widths are the factory device tree's (ad-hoc-bus):
//   registers  processors - SH5 - SN15 - CN0 - USB, storage, clocks
//   data       USB and storage - SN9 - SN0 - memory
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { CORAL_BUSES=5, CORAL_BUS_BYTES=16, CORAL_BUS_DATA=2048 };    // MiB/s, above two fast storage lanes
static const struct { const char *name; uint16_t mib; } coral_bus[CORAL_BUSES]={
    {"SH5",0},{"SN15",0},{"CN0",0},{"SN9",CORAL_BUS_DATA},{"SN0",CORAL_BUS_DATA}
};

// Commit, valid, average and peak, in the units of the manager's own data: bytes
// per second and width. Without a rate: the least that keeps the bus on. 0: refused.
static inline uint32_t coral_bus_word(const uint8_t *aux,unsigned length,unsigned mib)
{
    if (!aux || length!=8) return 0;
    const uint32_t unit=aux[0] | aux[1]<<8 | aux[2]<<16 | (uint32_t)aux[3]<<24;
    const unsigned width=aux[4] | aux[5]<<8;
    if (unit<1000 || !width || width>256) return 0;
    uint64_t v=(((uint64_t)mib<<20)*width/CORAL_BUS_BYTES+unit-1)/unit;
    if (!v) v=1;
    if (v>16383) v=16383;
    return 3u<<29 | (uint32_t)v<<14 | (uint32_t)v;
}
