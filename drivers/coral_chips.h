// SPDX-License-Identifier: MIT
// Who is there: the two speaker amplifiers (CS35L36), the microphones' chip
// (IA8508) and what is plugged into the USB-C port. Asking only. No register of
// an amplifier is written, there is no code here that could, so nothing here can
// drive a speaker. Pins and addresses are the factory device tree's, register
// numbers were read from Linux's and Google's drivers as facts. tests/chips.c.
#pragma once
#include "coral_wire.h"

// ---- the amplifiers on i2c@c94000 -------------------------------------------
enum { AMP_SDA=27, AMP_SCL=28, AMP_ID=0x35a36,
       AMP_REG_ID=0, AMP_REG_OTP=0x478, AMP_REG_REV=0x200c, AMP_REG_POWER1=0x2014, AMP_REG_POWER2=0x2018, AMP_REG_INT1=0xd00000 };
static const struct coral_amp { const char *name; uint8_t address,reset; } coral_amps[]={{"top",0x41,35},{"bottom",0x40,148}};
struct coral_amp_look { uint32_t id,revision,otp,power1,power2,status; enum coral_wire_code code; };

// The register's number goes out, its value comes in. Four bytes each.
static inline bool amp_read(struct coral_wire *w,const struct coral_io *io,uint8_t address,uint32_t reg,uint32_t *v,enum coral_wire_code *code)
{
    const uint8_t out[4]={(uint8_t)(reg>>24),(uint8_t)(reg>>16),(uint8_t)(reg>>8),(uint8_t)reg};
    uint8_t in[4]={0};
    *code=coral_wire(w,io,AMP_SDA,AMP_SCL,address,out,4,in,4);
    *v=(uint32_t)in[0]<<24|(uint32_t)in[1]<<16|(uint32_t)in[2]<<8|in[3];
    return *code==WIRE_OK;
}
// One amplifier out of reset, asked, and into reset again. Fresh from its reset
// it is powered down. True if it is one and says so.
static inline bool coral_amp_ask(const struct coral_io *io,const struct coral_amp *a,struct coral_amp_look *look)
{
    struct coral_wire w={.allowed=&a->address,.count=1};
    struct coral_pins reset={.io=io};
    *look=(struct coral_amp_look){.code=WIRE_REFUSED};
    if (!coral_pin_keep(&reset,a->reset)) return false;
    coral_pin_set(&reset,0,PIN_OUT,false);
    io->pause(2000);
    coral_pin_set(&reset,0,PIN_OUT,true);
    io->pause(2100);
    bool ok=amp_read(&w,io,a->address,AMP_REG_ID,&look->id,&look->code) && look->id==AMP_ID &&
        amp_read(&w,io,a->address,AMP_REG_REV,&look->revision,&look->code) &&
        amp_read(&w,io,a->address,AMP_REG_OTP,&look->otp,&look->code) &&
        amp_read(&w,io,a->address,AMP_REG_POWER1,&look->power1,&look->code) &&
        amp_read(&w,io,a->address,AMP_REG_POWER2,&look->power2,&look->code) &&
        amp_read(&w,io,a->address,AMP_REG_INT1,&look->status,&look->code);
    coral_pin_set(&reset,0,PIN_OUT,false);
    io->pause(1000);
    coral_pins_back(&reset);
    return ok && !(look->power1&1);
}

// ---- the microphones' chip on spi@a8c000 ------------------------------------
// Its core supply is LDO A9, which the storage lives on as well and which is
// therefore on. Its clock is the crystal's third buffer.
enum { EAR_MISO=92, EAR_MOSI=93, EAR_CLOCK=94, EAR_SELECT=95, EAR_RESET=143, EAR_POWER_VALID=151,
       EAR_REG_STATUS=0x58000024, EAR_REG_ID=0x58000034, EAR_REG_ROM=0x58000038 };
struct coral_ear_look { uint32_t status,id,rom; };

// Bytes both ways, by hand: the clock rests low, a bit is put out as it rises
// and taken as it falls (spi-cpha).
static inline uint8_t ear_byte(struct coral_pins *p,uint8_t out)
{
    uint8_t in=0;
    for (unsigned i=0;i<8;i++) {
        coral_pin_set(p,2,PIN_OUT,true);
        coral_pin_set(p,1,PIN_OUT,out>>(7-i)&1);
        p->io->pause(2);
        in=(uint8_t)(in<<1|(p->io->read(p->at[0]+4)&1));
        coral_pin_set(p,2,PIN_OUT,false);
        p->io->pause(2);
    }
    return in;
}
// Its address halved with the top bit for a read, twelve empty bytes, the word.
static inline uint32_t ear_read(struct coral_pins *p,uint32_t reg)
{
    uint32_t a=reg>>1|1u<<31,v=0;
    coral_pin_set(p,3,PIN_OUT,false);
    p->io->pause(5);
    for (unsigned i=0;i<4;i++) (void)ear_byte(p,(uint8_t)(a>>(24-8*i)));
    for (unsigned i=0;i<12;i++) (void)ear_byte(p,0);
    for (unsigned i=0;i<4;i++) v=v<<8|ear_byte(p,0);
    coral_pin_set(p,3,PIN_OUT,true);
    p->io->pause(5);
    return v;
}
// Through its reset, as Google's driver takes it, into its own ROM. Three words
// read. True if they are neither all zeroes nor all ones.
static inline bool coral_ear_ask(const struct coral_io *io,struct coral_ear_look *look)
{
    struct coral_pins bus={.io=io},lines={.io=io};
    *look=(struct coral_ear_look){0};
    if (!coral_pin_keep(&lines,EAR_RESET) || !coral_pin_keep(&lines,EAR_POWER_VALID) || !coral_pin_keep(&bus,EAR_MISO) ||
        !coral_pin_keep(&bus,EAR_MOSI) || !coral_pin_keep(&bus,EAR_CLOCK) || !coral_pin_keep(&bus,EAR_SELECT)) return false;
    coral_pin_set(&bus,0,0,false);
    coral_pin_set(&bus,1,PIN_OUT,false);
    coral_pin_set(&bus,2,PIN_OUT,false);
    coral_pin_set(&bus,3,PIN_OUT,true);
    coral_pin_set(&lines,1,PIN_OUT,false);
    coral_pin_set(&lines,0,PIN_OUT,false);
    io->pause(20000);
    coral_pin_set(&lines,0,PIN_OUT,true);
    io->pause(3000);
    coral_pin_set(&lines,1,PIN_OUT,true);
    io->pause(20000);
    look->status=ear_read(&bus,EAR_REG_STATUS);
    look->id=ear_read(&bus,EAR_REG_ID);
    look->rom=ear_read(&bus,EAR_REG_ROM);
    // Held in reset again before the lines go back.
    coral_pin_set(&lines,1,PIN_OUT,false);
    coral_pin_set(&lines,0,PIN_OUT,false);
    io->pause(1000);
    coral_pins_back(&bus);
    coral_pins_back(&lines);
    return look->id && look->id!=UINT32_MAX;
}

// ---- the port ---------------------------------------------------------------
// PM8150B's Type-C block, read only. Its bits as in Google's smb5-reg.h, how they
// settle as in iPadOS-nabu's typec_pm8150b.h.
enum { PORT_ID=0x215, PORT_SINK=0x06, PORT_SOURCE=0x08, PORT_MISC=0x0b, PORT_MODE=0x44 };
enum coral_port { PORT_EMPTY, PORT_SETTLING, PORT_FED, PORT_DEVICE, PORT_ANALOG, PORT_WET, PORT_ODD };
static inline enum coral_port coral_port_what(uint8_t source,uint8_t misc)
{
    if (!(misc&1)) return misc&0x80 ? PORT_WET : PORT_EMPTY;
    if (!(misc&8)) return PORT_SETTLING;
    if (!(misc&0x40)) return PORT_FED;                      // The other side gives the power: a computer, a charger
    source&=0x1f;
    if (source&(8|4)) return PORT_DEVICE;                   // Rd: headphones with a converter of their own, a hub
    return source&1 ? PORT_ANALOG : PORT_ODD;               // Ra on both: headphones that want the phone's analog sound
}
