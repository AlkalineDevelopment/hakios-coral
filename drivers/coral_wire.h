// SPDX-License-Identifier: MIT
// An I2C bus by hand on two pins of the SoC, for chips that are asked a few
// words now and then: no clock and no rail of a serial engine to turn on. Both
// lines are only ever pulled low or let go. tests/camera.c watches the lines.
#pragma once
#include <stdbool.h>
#include <stdint.h>

struct coral_io {
    uint32_t (*read)(uint32_t physical);
    void (*write)(uint32_t physical,uint32_t value);
    void (*pause)(unsigned us);
};

// The pins that are used, in their tiles (Linux: pinctrl-sm8150.c). 0: refuse.
static inline uint32_t coral_pin(unsigned n)
{
    if ((n>=13 && n<=15) || (n>=17 && n<=20) || (n>=31 && n<=36) || n==39 || n==40 || (n>=92 && n<=95)) return 0x03900000+0x1000*n;
    if (n==27 || n==28) return 0x03500000+0x1000*n;
    if (n==102 || n==103) return 0x03900000+0x1000*n;
    if ((n>=131 && n<=135) || n==143 || n==148 || n==151) return 0x03d00000+0x1000*n;
    return 0;
}
// A pin's word: pull [1:0], function [5:2], drive [8:6], output [9]. What is
// above belongs to whoever set it. The next word: level [0], what it drives [1].
enum { PIN_MASK=0x3ff, PIN_DOWN=1, PIN_UP=3, PIN_OUT=1<<9, PIN_4MA=1<<6 };

struct coral_pins { const struct coral_io *io; uint32_t at[4],cfg[4],level[4]; unsigned count; };
static inline bool coral_pin_keep(struct coral_pins *p,unsigned n)
{
    uint32_t at=coral_pin(n);
    if (!at || p->count==4) return false;
    p->at[p->count]=at;
    p->cfg[p->count]=p->io->read(at);
    p->level[p->count++]=p->io->read(at+4);
    return true;
}
static inline void coral_pin_set(struct coral_pins *p,unsigned i,uint32_t cfg,bool high)
{
    p->io->write(p->at[i]+4,high ? 2 : 0);
    p->io->write(p->at[i],(p->cfg[i]&~(uint32_t)PIN_MASK)|cfg);
}
static inline void coral_pins_back(struct coral_pins *p)
{
    while (p->count) {
        unsigned i=--p->count;
        p->io->write(p->at[i]+4,p->level[i]&2);
        p->io->write(p->at[i],p->cfg[i]);
    }
}

enum coral_wire_code { WIRE_OK, WIRE_NO_ANSWER, WIRE_BUSY, WIRE_STUCK, WIRE_REFUSED };
// Only the listed addresses are ever put on the wire.
struct coral_wire { struct coral_pins pins; const uint8_t *allowed; unsigned count; bool stuck; };

static inline void wire_line(struct coral_wire *w,unsigned line,bool high)
{
    coral_pin_set(&w->pins,line,PIN_UP|(high ? 0 : PIN_OUT),false);
}
static inline bool wire_level(struct coral_wire *w,unsigned line) { return w->pins.io->read(w->pins.at[line]+4)&1; }
static inline bool wire_bit(struct coral_wire *w,bool out)
{
    if (w->stuck) return true;
    wire_line(w,0,out);
    w->pins.io->pause(5);
    wire_line(w,1,true);
    // A chip may hold the clock until it is ready.
    for (unsigned i=0;i<100 && !wire_level(w,1);i++) w->pins.io->pause(10);
    if (!wire_level(w,1)) { w->stuck=true; return true; }
    w->pins.io->pause(5);
    bool in=wire_level(w,0);
    wire_line(w,1,false);
    return in;
}
static inline void wire_start(struct coral_wire *w)
{
    wire_line(w,0,true);
    w->pins.io->pause(5);
    wire_line(w,1,true);
    w->pins.io->pause(5);
    wire_line(w,0,false);
    w->pins.io->pause(5);
    wire_line(w,1,false);
}
static inline bool wire_out(struct coral_wire *w,uint8_t v)
{
    for (int i=7;i>=0;i--) wire_bit(w,v>>i&1);
    return !wire_bit(w,true);
}

// Bytes out and, if any are wanted, a second start and bytes in. The pins are
// taken for this one transfer and go back as they were.
static inline enum coral_wire_code coral_wire(struct coral_wire *w,const struct coral_io *io,unsigned sda,unsigned scl,
                                              uint8_t address,const uint8_t *out,unsigned sent,uint8_t *in,unsigned wanted)
{
    bool known=false,ok;
    for (unsigned i=0;i<w->count;i++) known|=w->allowed[i]==address;
    if (!known || !sent) return WIRE_REFUSED;
    w->pins=(struct coral_pins){.io=io};
    w->stuck=false;
    if (!coral_pin_keep(&w->pins,sda) || !coral_pin_keep(&w->pins,scl)) return WIRE_REFUSED;
    wire_line(w,0,true);
    wire_line(w,1,true);
    io->pause(10);
    if (!wire_level(w,0) || !wire_level(w,1)) { coral_pins_back(&w->pins); return WIRE_BUSY; }
    wire_start(w);
    ok=wire_out(w,(uint8_t)(address<<1));
    for (unsigned i=0;ok && i<sent;i++) ok=wire_out(w,out[i]);
    if (ok && wanted) {
        wire_start(w);
        ok=wire_out(w,(uint8_t)(address<<1|1));
        for (unsigned i=0;ok && i<wanted;i++) {
            uint8_t v=0;
            for (unsigned b=0;b<8;b++) v=(uint8_t)(v<<1|wire_bit(w,true));
            wire_bit(w,i+1==wanted);
            in[i]=v;
        }
    }
    wire_line(w,0,false);
    io->pause(5);
    wire_line(w,1,true);
    io->pause(5);
    wire_line(w,0,true);
    io->pause(5);
    coral_pins_back(&w->pins);
    return w->stuck ? WIRE_STUCK : ok ? WIRE_OK : WIRE_NO_ANSWER;
}
