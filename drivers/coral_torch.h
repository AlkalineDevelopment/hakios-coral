// SPDX-License-Identifier: APSL-2.0
// The two rear LEDs as a flashlight, by the flash part of PM8150L. Registers, checks
// and order follow iPadOS-nabu's camera_nabu.h, for the same chip with one LED, see
// NOTICE.md. The device tree allows 300 mA each here. This gives 100 at most, looks
// for faults and heat while they are lit, and any surprise puts them out for good.
// tests/torch.c.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { TORCH_TYPE=0x04, TORCH_OPEN_SHORT=0x08, TORCH_DROOP=0x09, TORCH_FAULTS=0x10, TORCH_TIMER=0x40, TORCH_CURRENT=0x43, TORCH_MODULE=0x46,
       TORCH_STEP=0x47, TORCH_STROBE=0x49, TORCH_LEDS=0x4c, TORCH_MOST_MA=100, TORCH_HEAT_KIND=0x05, TORCH_HEAT=0x08 };
struct coral_torch_io {
    bool (*read)(uint8_t reg,uint8_t *v),(*write)(uint8_t reg,uint8_t v);
    bool (*heat)(uint8_t reg,uint8_t *v);       // The chip's own thermometer
};
struct coral_torch { const struct coral_torch_io *io; bool found,lit,broken; const char *why; uint32_t level; };

static inline bool torch_ours(uint8_t r) { return (r>=TORCH_TIMER && r<=TORCH_TIMER+1) || (r>=TORCH_CURRENT && r<=TORCH_CURRENT+1) || r==TORCH_MODULE ||
                                                  r==TORCH_STEP || (r>=TORCH_STROBE && r<=TORCH_STROBE+1) || r==TORCH_LEDS; }
static inline bool torch_bits(struct coral_torch *t,uint8_t reg,uint8_t mask,uint8_t v)
{
    uint8_t old=0,back=0;
    if (!torch_ours(reg) || !t->io->read(reg,&old)) return false;
    v=(uint8_t)((old&~mask)|(v&mask));
    return v==old || (t->io->write(reg,v) && t->io->read(reg,&back) && back==v);
}
// Out, whatever is wrong: nothing here waits for something else to work.
static inline bool coral_torch_out(struct coral_torch *t)
{
    bool ok=false;
    for (unsigned i=0;i<3 && !ok;i++) {
        bool a=torch_bits(t,TORCH_LEDS,3,0),b=torch_bits(t,TORCH_MODULE,0x80,0);
        ok=a && b;
    }
    if (ok) { (void)torch_bits(t,TORCH_CURRENT,0x7f,0); (void)torch_bits(t,TORCH_CURRENT+1,0x7f,0); t->lit=false; t->level=0; }
    return ok;
}
static inline bool torch_fail(struct coral_torch *t,const char *why)
{
    t->broken=true;
    t->why=why;
    (void)coral_torch_out(t);
    return false;
}
// Looked at before the light and ten times a second while it is on.
static inline bool coral_torch_well(struct coral_torch *t)
{
    uint8_t fault=0,wire=0,droop=0,kind=0,heat=0;
    if (t->broken) return false;
    if (!t->io->read(TORCH_FAULTS,&fault) || !t->io->read(TORCH_OPEN_SHORT,&wire) || !t->io->read(TORCH_DROOP,&droop)) return torch_fail(t,"it does not answer");
    if (!t->io->heat(TORCH_HEAT_KIND,&kind) || !t->io->heat(TORCH_HEAT,&heat)) return torch_fail(t,"no temperature");
    if (kind==8 ? heat&3 : heat>>4&7) return torch_fail(t,"the chip is hot");
    if (fault&1 || wire) return torch_fail(t,"an LED is open or short");
    if (droop&0x10) return torch_fail(t,"the battery gives in");
    return true;
}
static inline bool coral_torch_find(struct coral_torch *t,const struct coral_torch_io *io)
{
    uint8_t type=0;
    *t=(struct coral_torch){.io=io};
    t->found=io->read(TORCH_TYPE,&type) && type==0x18;
    if (!t->found) { t->broken=true; t->why="not the flash part"; }
    return t->found;
}
// 0 to 1000 for both together.
static inline bool coral_torch_set(struct coral_torch *t,uint32_t level)
{
    if (level>1000) level=1000;
    if (t->broken) return !level && !t->lit;
    if (!level) return !t->lit || coral_torch_out(t) || torch_fail(t,"it does not go out");
    if (!coral_torch_well(t)) return false;
    // Steps of 5 mA for little light, of 12.5 for more.
    uint32_t ua=TORCH_MOST_MA*level;
    if (ua<5000) ua=5000;
    bool fine=ua<=20000;
    uint8_t code=(uint8_t)(ua/(fine ? 5000 : 12500)-1);
    bool ok=torch_bits(t,TORCH_STEP,0x0f,fine ? 0x0f : 0);
    for (uint8_t i=0;i<2;i++)
        ok=ok && torch_bits(t,TORCH_STROBE+i,4,0) && torch_bits(t,TORCH_CURRENT+i,0x7f,code) && torch_bits(t,TORCH_TIMER+i,0xff,0x13);
    ok=ok && torch_bits(t,TORCH_MODULE,0x80,0x80) && torch_bits(t,TORCH_LEDS,3,3);
    t->lit=true;                                            // Also half done: out takes all of it back
    if (!ok) return torch_fail(t,"a register does not read back");
    t->level=level;
    return true;
}
