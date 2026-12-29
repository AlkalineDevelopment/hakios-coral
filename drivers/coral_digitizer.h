// SPDX-License-Identifier: MIT
// Encode one FTM5 contact change and the other fingers still on the screen.
// The driver supplies the normalized coordinates. No coordinates are logged.
#pragma once
#include "coral_contacts.h"

#define CORAL_DIGITIZER_FROM_EDGE_TIP 0x800u

// Since iOS 26 the event service reader expects the 28-byte queue header in
// front of every record, and digitizer values as doubles. It takes older
// records without converting them, which loses every finger.
struct __attribute__((packed,aligned(4))) coral_transducer {
    uint64_t timestamp, sender;
    uint32_t flags, attributes, count;
    uint32_t size, type, options, depth;
    uint64_t x, y, z;
    uint32_t index, kind, identity, changes, children, buttons;
    uint64_t tip, barrel, twist;
    uint32_t orientation, reserved;
    uint64_t quality, density, irregularity, major, minor, accuracy;
    uint64_t generation, updated;
};
_Static_assert(sizeof(struct coral_transducer)==188,"queue header and digitizer record");
#define CORAL_DIGITIZER_RECORD 160u

struct coral_digitizer_frame {
    struct coral_transducer nodes[1+CORAL_FINGERS];
};

// The bits of v/65536 as a double. The kernel has no floating point.
static inline uint64_t coral_fixed_double(uint32_t v)
{
    if (!v) return 0;
    unsigned top=31u-(unsigned)__builtin_clz(v);
    return (uint64_t)(1023u-16u+top)<<52 | (((uint64_t)v<<(52-top)) & ((1ull<<52)-1));
}

// Called only from the contact thread, with its own snapshot of the FIFO.
// One hand comes first, then a record for each finger.
static inline unsigned coral_digitizer_encode(struct coral_digitizer_frame *frame,
    const struct coral_contacts *state, struct coral_sample change, uint64_t stamp, uint64_t sender)
{
    if (!frame || !state || !stamp || !sender || change.id>=CORAL_FINGERS ||
        (change.action!=CONTACT_DOWN && change.action!=CONTACT_MOVE && change.action!=CONTACT_UP))
        return 0;
    const struct coral_point *p=&state->finger[change.id];
    if (p->down!=(change.action!=CONTACT_UP) || p->x!=change.x || p->y!=change.y) return 0;

    *frame=(struct coral_digitizer_frame){0};
    unsigned count=1;
    struct coral_transducer *hand=&frame->nodes[0];
    unsigned mask=change.action==CONTACT_MOVE ? 4u : 3u; // position or range and contact
    bool any=false;
    for (unsigned i=0; i<CORAL_FINGERS; ++i) {
        const struct coral_point *point=&state->finger[i];
        if (!point->down && i!=change.id) continue;
        if (point->x>65535 || point->y>65535) return 0;
        any|=point->down;
        struct coral_transducer *node=&frame->nodes[count++];
        node->options=0x80001u | (point->down ? 0x30000u : 0);
        node->depth=1;
        node->x=coral_fixed_double(point->x);
        node->y=coral_fixed_double(point->y);
        node->index=i+1;
        node->kind=2; // finger
        node->identity=i+2;
        node->changes=i==change.id ? mask : 0;
        if (point->edge) node->changes|=CORAL_DIGITIZER_FROM_EDGE_TIP;
        hand->children|=node->changes;
        node->tip=point->down ? coral_fixed_double(65536) : 0; // binary contact, no force sensor
        node->orientation=2;
        node->quality=node->density=node->irregularity=coral_fixed_double(65536);
        node->major=node->minor=coral_fixed_double(5u*65536u); // IOHID finger constructor defaults
    }
    // Built-in always. Range and Touch must both clear on the last lift.
    unsigned flags=1u | (any ? 0x30000u : 0);
    hand->options=flags|0x80010u; // built-in, display-integrated collection
    hand->x=coral_fixed_double(p->x);
    hand->y=coral_fixed_double(p->y);
    hand->kind=3;
    hand->changes=mask&~1u;
    for (unsigned i=0; i<count; ++i) {
        struct coral_transducer *node=&frame->nodes[i];
        node->timestamp=stamp;
        node->sender=sender;
        node->flags=flags;
        // Only the first count is read. IOKit numbers the others.
        node->count=i ? i : count;
        node->size=CORAL_DIGITIZER_RECORD;
        node->type=11; // digitizer
    }
    return count*sizeof(*hand);
}
