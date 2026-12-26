// SPDX-License-Identifier: MIT
#pragma once
#include "keys.h"

#define TRAIL_COUNT 512
struct trace_node {
    uint16_t x, y;
    uint8_t finger, action;
};
struct stroke {
    unsigned x, y, start_x, start_y;
    bool active, moved;
};
struct contact_test {
    struct keys keys;
    struct stroke slots[10];
    struct trace_node trail[TRAIL_COUNT];
    unsigned count, held, taps, drags, moves, lifts, presses, error;
    unsigned x, y, invalid, packets;
};

static inline void trace_record(struct contact_test *t, const struct hakios_touch *s)
{
    unsigned id=s->finger;
    if (s->type==HAKIOS_BUTTON_DOWN || s->type==HAKIOS_BUTTON_UP) {
        if (!accept_key(&t->keys,s->type,id)) ++t->invalid;
        return;
    }
    if (s->type<HAKIOS_TOUCH_DOWN || s->type>HAKIOS_TOUCH_UP ||
        s->x>65535 || s->y>65535 || id>=10) {
        ++t->invalid;
        return;
    }
    struct stroke *p=&t->slots[id];
    unsigned x=(s->x*1439u+32767u)/65535u, y=(s->y*3039u+32767u)/65535u;
    if (s->type==HAKIOS_TOUCH_DOWN) {
        if (p->active) ++t->invalid;
        else ++t->held;
        *p=(struct stroke){.start_x=x, .start_y=y, .active=true};
        ++t->presses;
    } else if (!p->active) {
        ++t->invalid;
        return;
    } else if (s->type==HAKIOS_TOUCH_UP) {
        if (p->moved) ++t->drags;
        else ++t->taps;
        ++t->lifts;
        --t->held;
        p->active=false;
    } else {
        int dx=(int)x-(int)p->start_x, dy=(int)y-(int)p->start_y;
        if (dx*dx+dy*dy>=80*80) p->moved=true;
        ++t->moves;
    }
    p->x=t->x=x;
    p->y=t->y=y;
    t->trail[t->count++ % TRAIL_COUNT]=(struct trace_node){x,y,id,s->type};
}

bool show_contact(const struct contact_test *t, unsigned seconds);
