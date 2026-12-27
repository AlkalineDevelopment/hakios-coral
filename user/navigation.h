// SPDX-License-Identifier: MIT
#pragma once
#include <board/input.h>
#include "monitor.h"

static inline void visit(struct monitor *s, unsigned view)
{
    s->view=view%N_VIEWS;
    s->visits|=1u<<s->view;
}

static inline void step_page(struct monitor *s, bool forward)
{
    visit(s,s->view+(forward ? 1 : N_VIEWS-1));
}

// The bottom row of controls is split into three 480-pixel targets.
// Gesture input stays in native panel orientation even when docked upside down.
static inline bool navigate(struct monitor *s, const struct hakios_touch *e)
{
    if (e->type==HAKIOS_BUTTON_DOWN || e->type==HAKIOS_BUTTON_UP) {
        if (e->finger!=HAKIOS_BUTTON_VOLUME_UP && e->finger!=HAKIOS_BUTTON_VOLUME_DOWN)
            return false;
        unsigned bit=1u<<e->finger;
        if (e->type==HAKIOS_BUTTON_DOWN) {
            s->held|=bit;
            return false;
        }
        if (!(s->held&bit)) return false;
        s->held&=~bit;
        step_page(s,e->finger==HAKIOS_BUTTON_VOLUME_UP);
        ++s->keys;
    } else {
        if (e->finger>=10 || e->x>65535 || e->y>65535) return false;
        unsigned x=(e->x*1439u+32767)/65535u, y=(e->y*3039u+32767)/65535u;
        if (e->type==HAKIOS_TOUCH_DOWN) {
            if (!s->touched || e->finger==s->finger) {
                s->finger=e->finger;
                s->x=x; s->y=y;
                s->touched=true;
            }
            return false;
        }
        if (e->type!=HAKIOS_TOUCH_UP || !s->touched || s->finger!=e->finger)
            return false;
        s->touched=false;
        int dx=(int)x-(int)s->x, dy=(int)y-(int)s->y;
        if (dx*dx>=180*180 && dx*dx>dy*dy) {
            step_page(s,dx<0);
            ++s->swipes;
        } else if (dx*dx+dy*dy<=120*120) {
            if (s->y>=2520 && y>=2520) visit(s,x/480);
            else if (s->view==FILES) s->file=(s->file+1)%3;
            else step_page(s,true);
            ++s->taps;
        } else return false;
    }
    ++s->inputs;
    return true;
}
