// SPDX-License-Identifier: MIT
// The lens of a rear camera: focus and steadying, both by an LC898123F40 with its own
// firmware and its own measured values in flash. Which words turn it on is in the
// phone's sensor files (actuatorDriver, OISDriver). Only the few commands below can
// be written, nothing that reaches the flash. tests/lens.c.
#pragma once
#include "coral_camera.h"

enum { LENS_FIRST=0xf000, LENS_SERVO=0xf010, LENS_STEADY=0xf012, LENS_KIND=0xf013, LENS_FOCUS=0xf01a, LENS_MIX=0xf01c, LENS_REST=0xf01f,
       LENS_BUSY=0xf100, LENS_MOST=1023, LENS_NONE=~0u };
struct coral_lens { struct coral_cam *cam; const struct coral_cam_table *table; uint8_t address; uint32_t focus,at; bool on,steady; };

static inline bool lens_words(struct coral_lens *l,uint16_t reg,uint32_t v)
{
    if (reg!=LENS_SERVO && reg!=LENS_STEADY && reg!=LENS_KIND && reg!=LENS_FOCUS && reg!=LENS_MIX && reg!=LENS_REST) return false;
    const uint8_t out[6]={(uint8_t)(reg>>8),(uint8_t)reg,(uint8_t)(v>>24),(uint8_t)(v>>16),(uint8_t)(v>>8),(uint8_t)v};
    l->cam->wire.allowed=&l->address;
    l->cam->wire.count=1;
    return coral_wire(&l->cam->wire,&l->cam->io->io,l->cam->wiring->sda,l->cam->wiring->scl,l->address,out,6,NULL,0)==WIRE_OK;
}
static inline bool lens_read(struct coral_lens *l,uint16_t reg,uint32_t *v)
{
    const uint8_t out[2]={(uint8_t)(reg>>8),(uint8_t)reg};
    uint8_t in[4]={0};
    l->cam->wire.allowed=&l->address;
    l->cam->wire.count=1;
    if (coral_wire(&l->cam->wire,&l->cam->io->io,l->cam->wiring->sda,l->cam->wiring->scl,l->address,out,2,in,4)!=WIRE_OK) return false;
    *v=(uint32_t)in[0]<<24|(uint32_t)in[1]<<16|(uint32_t)in[2]<<8|in[3];
    return true;
}
static inline bool lens_ready(struct coral_lens *l,unsigned ms)
{
    uint32_t v=1;
    for (unsigned i=0;i<=ms;i++) {
        if (lens_read(l,LENS_BUSY,&v) && !v) return true;
        l->cam->io->io.pause(1000);
    }
    return false;
}
static inline bool lens_say(struct coral_lens *l,uint16_t reg,uint32_t v) { return lens_ready(l,100) && lens_words(l,reg,v); }

// 0 is far away and 1023 as near as it gets, the way iOS's side counts and the chip does: ten
// bits. Two more, and it went four times through its way while the number went once.
static inline bool coral_lens_focus(struct coral_lens *l,uint32_t to)
{
    if (!l->on) return false;
    if (to>LENS_MOST) to=LENS_MOST;
    // It may still be at the last one. It takes the newest.
    if (!lens_ready(l,4) || !lens_words(l,LENS_FOCUS,l->focus|to)) return false;
    l->at=to;
    return true;
}
// The camera is on. No lens there, or one that says nothing: the pictures come without focus.
static inline bool coral_lens_on(struct coral_lens *l,struct coral_cam *cam,const struct coral_cam_table *t,uint32_t at)
{
    *l=(struct coral_lens){.cam=cam,.table=t,.at=LENS_NONE};
    if (t->id==0x363) { l->address=0x3b; l->focus=0x20000; }
    else if (t->id==0x481) { l->address=0x3c; l->focus=0x30000; }
    else return false;
    // The servo that holds the lens on all three axes, then the steadying for moving pictures.
    if (!lens_ready(l,200) || !lens_words(l,LENS_REST,0) || !lens_say(l,LENS_SERVO,7)) return false;
    l->on=true;
    l->steady=lens_say(l,LENS_STEADY,1);
    cam->io->io.pause(10);
    l->steady=l->steady && lens_say(l,LENS_MIX,1) && lens_say(l,LENS_REST,0) && lens_say(l,LENS_SERVO,7) && lens_say(l,LENS_KIND,2);
    return coral_lens_focus(l,at);
}
// Let go before its supply does, as the phone's files have it.
static inline void coral_lens_off(struct coral_lens *l)
{
    if (!l->on) return;
    (void)(lens_say(l,LENS_STEADY,0) && lens_say(l,LENS_MIX,0) && lens_say(l,LENS_SERVO,0x70000) && lens_say(l,LENS_REST,2));
    l->on=l->steady=false;
}
