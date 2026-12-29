// SPDX-License-Identifier: MIT
// One built-in IOHID keyboard event on the consumer usage page.
// The key numbers are the three physical PMIC records in board/input.h.
#pragma once
#include <stdint.h>
#include <stdbool.h>

struct __attribute__((packed,aligned(4))) coral_key_event {
    uint64_t timestamp,sender;
    uint32_t options,attributes,count;
    uint32_t size,type,flags,depth;
    uint16_t page,usage;
    uint32_t down,reserved,press_count;
};

static inline bool coral_key_encode(struct coral_key_event *event,unsigned key,
                                    bool down,uint64_t stamp,uint64_t sender)
{
    if (!event || !stamp || !sender || !key || key>3) return false;
    event->timestamp=stamp;
    event->sender=sender;
    event->options=1;
    event->attributes=0;
    event->count=1;
    event->size=32;
    event->type=3;
    event->flags=0x11;
    event->depth=0;
    event->page=0x0c;
    event->usage=key==1 ? 0x30 : key==2 ? 0xe9 : 0xea;
    event->down=down;
    event->reserved=0;
    event->press_count=1;
    return true;
}
