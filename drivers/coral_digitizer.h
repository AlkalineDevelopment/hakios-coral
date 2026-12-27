// SPDX-License-Identifier: MIT
// Encode one FTM5 contact change and the other fingers still on the screen.
// The driver supplies the normalized coordinates. No coordinates are logged.
#pragma once
#include "coral_contacts.h"

struct coral_transducer {
    uint32_t size, type, options, depth;
    uint32_t x, y, z, index, kind, identity;
    uint32_t changes, children, buttons, tip, barrel, twist;
    uint32_t orientation, quality, density, irregularity, major, minor;
    uint32_t reserved[4];
};

struct __attribute__((packed,aligned(4))) coral_digitizer_frame {
    uint64_t timestamp, sender;
    uint32_t options, attributes, count;
    struct coral_transducer nodes[1+CORAL_FINGERS];
};

// Called only from the contact thread, with its own snapshot of the FIFO.
// The queue header precedes one hand and the child transducer records.
static inline unsigned coral_digitizer_encode(struct coral_digitizer_frame *frame,
    const struct coral_contacts *state, struct coral_sample change, uint64_t stamp, uint64_t sender)
{
    if (!frame || !state || !stamp || !sender || change.id>=CORAL_FINGERS ||
        (change.action!=CONTACT_DOWN && change.action!=CONTACT_MOVE && change.action!=CONTACT_UP))
        return 0;
    const struct coral_point *p=&state->finger[change.id];
    if (p->down!=(change.action!=CONTACT_UP) || p->x!=change.x || p->y!=change.y) return 0;

    *frame=(struct coral_digitizer_frame){0};
    frame->timestamp=stamp;
    frame->sender=sender;
    frame->count=1;
    unsigned mask=change.action==CONTACT_MOVE ? 4u : 3u; // position or range and contact
    bool any=false;
    for (unsigned i=0; i<CORAL_FINGERS; ++i) {
        const struct coral_point *point=&state->finger[i];
        if (!point->down && i!=change.id) continue;
        if (point->x>65535 || point->y>65535) return 0;
        any|=point->down;
        struct coral_transducer *node=&frame->nodes[frame->count++];
        node->size=sizeof(*node);
        node->type=11; // digitizer
        node->options=0x80001u | (point->down ? 0x30000u : 0);
        node->depth=1;
        node->x=point->x;
        node->y=point->y;
        node->index=i+1;
        node->kind=2; // finger
        node->identity=i+2;
        node->changes=i==change.id ? mask : 0;
        node->tip=point->down ? 65536u : 0; // binary contact, no force sensor
        node->orientation=2;
        node->quality=node->density=node->irregularity=65536u;
        node->major=node->minor=5u*65536u; // IOHID finger constructor defaults
    }
    struct coral_transducer *hand=&frame->nodes[0];
    hand->size=sizeof(*hand);
    hand->type=11;
    frame->options=any ? 0x30001u : 0x20001u;
    hand->options=frame->options|0x80010u; // built-in, display-integrated collection
    hand->x=p->x;
    hand->y=p->y;
    hand->kind=3;
    hand->changes=mask&~1u;
    hand->children=mask;
    return 28u+frame->count*sizeof(*hand);
}
