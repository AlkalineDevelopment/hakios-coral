// SPDX-License-Identifier: MIT
// Why the phone restarts, for its bootloader: seven bits in the power-on block of
// PM8150 that live through a reset. Google's own kernel writes them for "adb reboot
// bootloader" and this phone's bootloader reads and clears them, so a note counts
// once. Nothing is flashed. Worked out in docs/macos-and-multiboot.md of the
// macos-research branch. tests/reason.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { BOOTNOTE_BLOCK=0x008 /* slave 0, 0x0800 */, BOOTNOTE_TYPE=0x04, BOOTNOTE_SUBTYPE=0x05, BOOTNOTE_NOTE=0x8f };
enum { BOOTNOTE_NONE=0, BOOTNOTE_FASTBOOT=2 };
struct coral_reason_io { bool (*read)(uint8_t reg,uint8_t *v),(*write)(uint8_t reg,uint8_t v); };

// Only these reasons, only this register, and only if it is that block. The lowest
// bit is somebody else's.
static inline bool coral_reason_set(const struct coral_reason_io *io,uint8_t reason)
{
    uint8_t type=0,subtype=0,old=0,now=0;
    if (reason!=BOOTNOTE_NONE && reason!=BOOTNOTE_FASTBOOT) return false;
    if (!io->read(BOOTNOTE_TYPE,&type) || !io->read(BOOTNOTE_SUBTYPE,&subtype) || type!=1 || subtype!=4 || !io->read(BOOTNOTE_NOTE,&old)) return false;
    uint8_t v=(uint8_t)((old&1)|reason<<1);
    return io->write(BOOTNOTE_NOTE,v) && io->read(BOOTNOTE_NOTE,&now) && now==v;
}
