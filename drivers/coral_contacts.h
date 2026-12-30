// SPDX-License-Identifier: MIT
// Decode ST FTM5 FIFO reports into HakiOS contact samples. See docs/touch.md.
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define CORAL_FINGERS 10
struct coral_point {
    unsigned x, y;
    bool down, edge;
};

struct coral_contacts {
    struct coral_point finger[CORAL_FINGERS];
};

enum coral_event { CONTACT_NONE, CONTACT_DOWN, CONTACT_MOVE, CONTACT_UP, CONTACT_INVALID };

struct coral_sample {
    enum coral_event action;
    unsigned id, x, y;
};

// FTM5 reports a position, not an iOS edge flag. Match the Mi 9
// landing strips in normalized coordinates (see docs/touch.md).
static inline bool contact_edge(unsigned x,unsigned y)
{
    return x*402u<16u*65535u || (65535u-x)*402u<16u*65535u || y*874u<16u*65535u || (65535u-y)*874u<34u*65535u;
}

// Keep the final position across release. The leave packet does not have
// to repeat the coordinates. Up to ten slots may be live simultaneously.
static inline struct coral_sample contact_decode(struct coral_contacts *state,
                                                  const uint8_t packet[8])
{
    const unsigned code=packet[0]&0xf3; // [3:2] carry major-axis bits
    const unsigned id=packet[1]>>4, tool=packet[1]&15;
    struct coral_sample result={.action=CONTACT_NONE, .id=id};
    if (code!=0x13 && code!=0x23 && code!=0x33) return result;
    if (id>=CORAL_FINGERS) {
        result.action=CONTACT_INVALID;
        return result;
    }
    struct coral_point *point=&state->finger[id];
    if (code==0x33 || (tool!=1 && tool!=2)) {
        // End a finger reclassified as a palm, never synthesize a new one.
        if (!point->down) return result;
        point->down=false;
        result.action=CONTACT_UP;
    } else {
        unsigned x=packet[2] | ((packet[3]&15u)<<8);
        unsigned y=(packet[3]>>4) | ((unsigned)packet[4]<<4);
        if (x>1439 || y>3039) {
            result.action=CONTACT_INVALID;
            return result;
        }
        // Accept motion first if an ENTER was lost at startup.
        result.action=point->down ? CONTACT_MOVE : CONTACT_DOWN;
        point->x=(x*65535u+719u)/1439u;
        point->y=(y*65535u+1519u)/3039u;
        // Keep the origin even when the finger moves away or lifts.
        if (!point->down) point->edge=contact_edge(point->x,point->y);
        point->down=true;
    }
    result.x=point->x;
    result.y=point->y;
    return result;
}
