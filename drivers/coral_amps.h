// SPDX-License-Identifier: MIT
// The two CS35L36 speaker amplifiers: set up, on, louder and quieter, off. Register
// numbers, the B0 chip's corrections and their order were read from Linux's
// cs35l36.c, the wiring's format from the factory's sm8150_floral.c and device tree,
// as facts. Their boost converter stays off here: they run on the battery's own
// voltage, which is a good deal less than the speakers are made for.
// Held in reset an amplifier is off whatever it was doing. tests/amps.c.
#pragma once
#include "coral_chips.h"

enum { AMP_KEY=0x20, AMP_PAC1=0xc00, AMP_PAC3=0xc08, AMP_OVERRIDE=0x2020, AMP_MUTE=0x2024, AMP_PLL=0x2c04, AMP_RATE=0x2c0c, AMP_WINDOW=0x2d10,
       AMP_ASP_PINS=0x4800, AMP_ASP_RATE=0x4804, AMP_ASP_FORMAT=0x4808, AMP_ASP_WIDTH=0x4818, AMP_ASP_SLOT=0x482c, AMP_ASP_ON=0x483c,
       AMP_SOURCE=0x4c00, AMP_VOLUME=0x6000, AMP_GAIN=0x6c04, AMP_DAC=0x7400, AMP_INT4=0xd0000c, AMP_INT4_NOW=0xd0002c, AMP_PATCH=0xe02800,
       AMP_LOWEST=816 /* 102 dB in eighths */, AMP_ANDROID_GAIN=17,
       AMP_BAD=1<<12|1<<16|1<<17|1<<18|1<<25|1<<26 /* short, boost, heat */, AMP_UNLOCKED=1<<13 };
enum coral_amp_code { AMP_FINE, AMP_SILENT, AMP_WRONG_ID, AMP_PATCH_STUCK, AMP_NOT_TAKEN, AMP_NO_CLOCK, AMP_FAULT };
static const char *const coral_amp_words[]={"fine","no answer","wrong id","correction did not finish","a register does not read back","no clock","a fault"};

struct coral_amp_unit {
    const struct coral_io *io;
    const struct coral_amp *amp;
    struct coral_wire wire;
    struct coral_pins reset;
    bool ready,on;
    uint32_t detail;
};
static inline bool amp_may(uint32_t r)
{
    static const uint32_t ours[]={AMP_KEY,AMP_PAC1,AMP_PAC3,AMP_REG_POWER1,AMP_REG_POWER2,AMP_OVERRIDE,AMP_MUTE,AMP_PLL,AMP_RATE,AMP_WINDOW,AMP_ASP_PINS,
        AMP_ASP_RATE,AMP_ASP_FORMAT,AMP_ASP_WIDTH,AMP_ASP_SLOT,AMP_ASP_ON,AMP_SOURCE,AMP_VOLUME,AMP_GAIN,AMP_DAC,AMP_REG_INT1,AMP_INT4,AMP_PATCH,
        0x3854,0x394c,0x7064,0x7418,0x7848,0x7850,0x7854,0x7858,0x785c,0x7860,0x7864,0x7868};
    for (unsigned i=0;i<sizeof(ours)/sizeof(ours[0]);i++) if (ours[i]==r) return true;
    return false;
}
static inline bool amp_get(struct coral_amp_unit *u,uint32_t r,uint32_t *v)
{
    enum coral_wire_code code;
    u->wire.allowed=&u->amp->address;
    u->wire.count=1;
    for (unsigned i=0;i<3;i++) if (amp_read(&u->wire,u->io,u->amp->address,r,v,&code)) return true;
    u->detail=r;
    return false;
}
static inline bool amp_put(struct coral_amp_unit *u,uint32_t r,uint32_t v)
{
    const uint8_t out[8]={(uint8_t)(r>>24),(uint8_t)(r>>16),(uint8_t)(r>>8),(uint8_t)r,(uint8_t)(v>>24),(uint8_t)(v>>16),(uint8_t)(v>>8),(uint8_t)v};
    u->detail=r;
    u->wire.allowed=&u->amp->address;
    u->wire.count=1;
    if (!amp_may(r)) return false;
    for (unsigned i=0;i<3;i++) if (coral_wire(&u->wire,u->io,AMP_SDA,AMP_SCL,u->amp->address,out,8,NULL,0)==WIRE_OK) return true;
    return false;
}
// Bits of a register, and it must have taken them.
static inline bool amp_set(struct coral_amp_unit *u,uint32_t r,uint32_t mask,uint32_t bits)
{
    uint32_t old,back;
    if (!amp_get(u,r,&old)) return false;
    uint32_t v=(old&~mask)|(bits&mask);
    if (v==old) return true;
    if (!amp_put(u,r,v) || !amp_get(u,r,&back)) return false;
    u->detail=r;
    return (back&mask)==(bits&mask);
}
static inline bool amp_unlock(struct coral_amp_unit *u,bool open)
{
    return amp_put(u,AMP_KEY,open ? 0x5555 : 0xcccc) && amp_put(u,AMP_KEY,open ? 0xaaaa : 0x3333);
}
// Off at once and without a word to the chip: its reset line.
static inline void coral_amp_cut(struct coral_amp_unit *u)
{
    if (u->reset.count) coral_pin_set(&u->reset,0,PIN_OUT,false);
    u->on=u->ready=false;
}
// The volume, in eighths of a dB under Android's loudest.
static inline bool coral_amp_volume(struct coral_amp_unit *u,uint32_t below)
{
    if (below>AMP_LOWEST) below=AMP_LOWEST;
    return u->ready && amp_set(u,AMP_VOLUME,0x3fff,((0u-below)&0x7ff)<<3|4);
}
static inline enum coral_amp_code amp_correct(struct coral_amp_unit *u)
{
    static const struct { uint32_t at,value; } fix[]={{0x7064,0x0929a800},{0x7850,0x2fa9},{0x7854,0x3f1d5},{0x7858,0x3f5e3},{0x785c,0x1137},{0x7860,0x1a7a5},
        {0x7864,0x2f16a},{0x7868,0x3e21},{0x7848,1},{0x3854,0x05180240},{0x7418,0x509001c8},{0x394c,0x028764bd}};
    uint32_t v=0;
    if (!amp_unlock(u,true)) return AMP_SILENT;
    u->io->pause(10000);
    if (!amp_put(u,AMP_PAC1,0) || !amp_put(u,AMP_PAC3,1) || !amp_put(u,AMP_PATCH,0x00dd0102) || !amp_put(u,AMP_PAC3,0) || !amp_put(u,AMP_PAC1,1)) return AMP_SILENT;
    u->io->pause(10000);
    for (unsigned i=0;;i++) {
        if (!amp_get(u,AMP_INT4,&v)) return AMP_SILENT;
        if (v&0x10000) break;
        if (i==100) return AMP_PATCH_STUCK;
        u->io->pause(200);
    }
    if (!amp_put(u,AMP_INT4,0x10000) || !amp_put(u,AMP_PAC1,0)) return AMP_SILENT;
    for (unsigned i=0;i<sizeof(fix)/sizeof(fix[0]);i++) if (!amp_put(u,fix[i].at,fix[i].value)) return AMP_SILENT;
    return amp_unlock(u,false) ? AMP_FINE : AMP_SILENT;
}
// Out of reset and set up, powered down, muted and at the lowest volume. slot: 0 the
// left channel, 1 the right one.
static inline enum coral_amp_code coral_amp_prepare(struct coral_amp_unit *u,const struct coral_io *io,const struct coral_amp *a,unsigned slot)
{
    uint32_t id=0;
    if (u->reset.count) coral_amp_cut(u);
    else {
        *u=(struct coral_amp_unit){.io=io,.amp=a,.reset={.io=io}};
        if (!coral_pin_keep(&u->reset,a->reset)) return AMP_SILENT;
        coral_pin_set(&u->reset,0,PIN_OUT,false);
    }
    io->pause(2000);
    coral_pin_set(&u->reset,0,PIN_OUT,true);
    io->pause(2100);
    enum coral_amp_code e=!amp_get(u,AMP_REG_ID,&id) ? AMP_SILENT : id!=AMP_ID ? AMP_WRONG_ID : amp_correct(u);
    if (!e) {
        const struct { uint32_t at,mask,bits; } set[]={
            {AMP_REG_POWER1,1,0},{AMP_MUTE,0x10,0x10},{AMP_SOURCE,0x7f,0},
            {AMP_REG_POWER2,0x30,0x10},                     // The boost off, the battery through
            {AMP_OVERRIDE,2,0},
            {AMP_ASP_PINS,0x2001c0,0x200100},               // The bit clock inverted and not ours, nothing sent back
            {AMP_ASP_RATE,7,0},{AMP_ASP_FORMAT,7,0},{AMP_ASP_WIDTH,0xff0000,32<<16},{AMP_ASP_SLOT,0x3f,slot},{AMP_ASP_ON,0x10000,0x10000},
            {AMP_RATE,0x1f,3},                              // 48 kHz
            {AMP_PLL,0x800,0x800},{AMP_PLL,0x7e0,0x28<<5},{AMP_PLL,0x10,0},{AMP_PLL,7,0},{AMP_PLL,0x800,0},{AMP_PLL,0x10,0x10},   // From the bit clock, 6.144 MHz
            {AMP_DAC,1,0},{AMP_GAIN,0x3e0,AMP_ANDROID_GAIN<<5},
        };
        for (unsigned i=0;!e && i<sizeof(set)/sizeof(set[0]);i++) if (!amp_set(u,set[i].at,set[i].mask,set[i].bits)) e=AMP_NOT_TAKEN;
        if (!e && (!amp_unlock(u,true) || !amp_set(u,AMP_WINDOW,0xffffff,16|36<<12) || !amp_unlock(u,false))) e=AMP_NOT_TAKEN;
    }
    u->ready=!e;
    if (!e && !coral_amp_volume(u,AMP_LOWEST)) e=AMP_NOT_TAKEN;
    if (e) { uint32_t at=u->detail; coral_amp_cut(u); u->detail=at; }
    return e;
}
// Nothing wrong so far? A fault cuts it at once.
static inline enum coral_amp_code coral_amp_look_after(struct coral_amp_unit *u)
{
    uint32_t v=0,now=0;
    enum coral_amp_code e=!u->on ? AMP_FAULT : !amp_get(u,AMP_REG_INT1,&v) || !amp_get(u,AMP_INT4_NOW,&now) ? AMP_SILENT :
        v&AMP_BAD ? AMP_FAULT : now&AMP_UNLOCKED ? AMP_NO_CLOCK : AMP_FINE;
    if (e) { coral_amp_cut(u); u->detail=e==AMP_FAULT ? v : now; }
    return e;
}
// Powered up and unmuted, still at the lowest volume. Only while the port's clock runs.
static inline enum coral_amp_code coral_amp_start(struct coral_amp_unit *u)
{
    if (!u->ready || !coral_amp_volume(u,AMP_LOWEST) || !amp_put(u,AMP_REG_INT1,~0u) || !amp_set(u,AMP_REG_POWER1,1,1)) { coral_amp_cut(u); return AMP_NOT_TAKEN; }
    u->io->pause(5000);
    u->on=true;
    enum coral_amp_code e=coral_amp_look_after(u);
    if (!e && (!amp_set(u,AMP_SOURCE,0x7f,8) || !amp_set(u,AMP_MUTE,0x10,0))) { coral_amp_cut(u); e=AMP_NOT_TAKEN; }
    return e;
}
// Quieter, muted, powered down, and ready for the next sound.
static inline void coral_amp_rest(struct coral_amp_unit *u)
{
    if (!u->on) return;
    bool ok=coral_amp_volume(u,AMP_LOWEST);
    u->io->pause(80000);                                    // 4 ms for every 6 dB
    ok=ok && amp_set(u,AMP_SOURCE,0x7f,0) && amp_set(u,AMP_MUTE,0x10,0x10) && amp_set(u,AMP_REG_POWER1,1,0);
    u->io->pause(2100);
    u->on=false;
    if (!ok) coral_amp_cut(u);
}
static inline void coral_amp_stop(struct coral_amp_unit *u)
{
    coral_amp_rest(u);
    coral_amp_cut(u);
}
