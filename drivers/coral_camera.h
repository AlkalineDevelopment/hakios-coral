// SPDX-License-Identifier: APSL-2.0
// The three cameras as far as their names: supplies, crystal clock and reset of
// one at a time, its id read, everything put back. The order of the supplies is
// the phone's own (tools/camera_sensors.py), the voltages are the factory device
// tree's and are checked against its limits before every write. The way through
// the camera's clocks follows iPadOS-nabu's camera.c on the same SoC, see
// NOTICE.md. tests/camera.c plays the phone.
//
// The buses of the cameras also have the drivers of the infrared lasers at 0x64
// and 0x65. No address but the three cameras' can be put on the wire here.
#pragma once
#include "coral_wire.h"

struct coral_cam_write { uint16_t at,value; uint8_t bytes; uint32_t us; };
struct coral_cam_mode {
    uint16_t width,height;
    uint8_t lanes,settle;
    uint32_t clock,line,frame,fps1000;
    uint8_t order;          // Of the colours: 3 is RGGB
    uint16_t count;
    const struct coral_cam_write *writes;
};
struct coral_cam_step { uint8_t kind,on,ms; };
struct coral_cam_table {
    char name[8];
    uint8_t address;
    uint16_t id_at,id;
    uint8_t ups,downs;
    struct coral_cam_step up[12],down[12];
    const struct coral_cam_mode *modes;
    unsigned mode_count;
    const struct coral_cam_write *init; unsigned init_count;
    const struct coral_cam_write *on; unsigned on_count;
    const struct coral_cam_write *off; unsigned off_count;
};

// ---- MAX77826, the cameras' own regulator, at 0x60 on GPIO 39 and 40 ---------
enum { CAM_PMIC=0x60, CAM_PMIC_ENABLE=102, CAM_PMIC_SDA=39, CAM_PMIC_SCL=40, CAM_PMIC_ID=0xcf,
       CAM_BUCK=16, CAM_BOOST=17, CAM_RAILS=17 };
// Supplies by number: LDO 1 to 15, the buck, the buck-boost. What each may be
// at all (regulators of MAX77826@60) and what these cameras want of it.
struct coral_cam_rail { uint8_t number; uint32_t uv,least,most; };
struct coral_cam_supply { uint8_t kind; struct coral_cam_rail rail; };
struct coral_cam_wiring {
    uint16_t id;
    uint8_t sda,scl,clock,clock_pin,reset;      // CCI's pins, MCLK's number and pin, PM8150L's GPIO
    struct coral_cam_supply supply[8];
};
static const struct coral_cam_wiring coral_cams[]={
    // qcom,cam-sensor@0, @1 and @2
    {0x363,31,32,2,15,9,{{3,{5,1800000,1800000,1800000}},{1,{14,2800000,2800000,2800000}},{2,{1,1100000,1100000,1100000}},
        {4,{12,2800000,2800000,2800000}},{6,{15,1850000,1850000,1850000}},{7,{6,2800000,2800000,2800000}},
        {12,{CAM_BUCK,1350000,1350000,1350000}},{13,{CAM_BOOST,3300000,3237500,4100000}}}},
    {0x481,33,34,2,15,7,{{3,{5,1800000,1800000,1800000}},{1,{13,2800000,2800000,2800000}},{2,{1,1100000,1100000,1100000}},
        {4,{12,2800000,2800000,2800000}},{7,{6,2800000,2800000,2800000}},
        {12,{CAM_BUCK,1350000,1350000,1350000}},{13,{CAM_BOOST,3300000,3237500,4100000}}}},
    {0x520,19,20,0,13,6,{{3,{11,1800000,1800000,1800000}},{1,{10,2800000,2800000,2800000}},{2,{3,1050000,1050000,1050000}},
        {12,{CAM_BUCK,1350000,1350000,1350000}},{13,{CAM_BOOST,3300000,3300000,4100000}}}},
};

// The chip's word for a voltage, or -1 for one that is not allowed or not one
// of its steps. The device tree's limits, inside the chip's own.
static inline int coral_cam_code(const struct coral_cam_rail *r)
{
    uint32_t base,step,least,most;
    if (!r->number || r->number>CAM_RAILS) return -1;
    if (r->number<=3) { base=600000; step=12500; least=600000; most=2187500; }
    else if (r->number<=15) { base=800000; step=25000; least=800000; most=3975000; }
    else if (r->number==CAM_BUCK) { base=500000; step=6250; least=500000; most=1800000; }
    else { base=2600000; step=12500; least=2600000; most=4187500; }
    if (r->uv<least || r->uv>most || r->uv<r->least || r->uv>r->most || (r->uv-base)%step) return -1;
    return (int)((r->uv-base)/step);
}
static inline uint8_t coral_cam_select(unsigned n) { return n<=15 ? (uint8_t)(0x1f+n) : n==CAM_BUCK ? 0x31 : 0x33; }
// The LDOs share four switch registers. The two converters have the fifth to
// themselves, they do not go on counting (Linux: max77826-regulator.c). Until run
// 190 they did here, the boost stayed off and no camera answered.
static inline uint8_t coral_cam_enable(unsigned n) { return n<=15 ? (uint8_t)(0x10+(n-1)/4) : 0x14; }
static inline uint8_t coral_cam_bit(unsigned n) { return n<=15 ? (uint8_t)(2u<<(n-1)%4*2) : n==CAM_BUCK ? 0x02 : 0x08; }

// ---- the whole --------------------------------------------------------------
enum coral_cam_code { CAM_OK, CAM_UNKNOWN, CAM_PMIC_SILENT, CAM_PMIC_WRITE, CAM_VOLTAGE, CAM_RAIL_IN_USE, CAM_NO_RESET,
                      CAM_NO_BUS_CLOCK, CAM_NO_DOMAIN, CAM_CLOCK_IN_USE, CAM_NO_CLOCK, CAM_SENSOR_SILENT, CAM_WRONG_ID,
                      CAM_NOT_BACK };
enum { CAM_GCC_AHB=0x0010b008, CAM_GCC_XO=0x0010b044, CAM_CC=0x0ad00000, CAM_GDSC=0xc1bc, CAM_MCLK=0x5004, CAM_PLL2=0x2000, CAM_PLL_RUN=0x28,
       PG_TYPE=4, PG_MODE=0x40, PG_VIN=0x41, PG_PULL=0x42, PG_OUT=0x44, PG_EN=0x46 };

struct coral_cam_io {
    struct coral_io io;
    // PM8150L's GPIO N, one register. False if it is not ours or does not answer.
    bool (*gpio_read)(unsigned n,uint8_t reg,uint8_t *value);
    bool (*gpio_write)(unsigned n,uint8_t reg,uint8_t value);
};
struct coral_cam {
    const struct coral_cam_io *io;
    const struct coral_cam_wiring *wiring;
    struct coral_wire wire;
    struct coral_pins enable,mclk;
    uint32_t rails_on;                          // By us, by number
    uint8_t gpio_found[5],pmic_id;
    bool pmic_on,gpio_taken,bus_on,domain_on,clock_on,pll_on;
    uint32_t ahb,xo,gdsc,rcg[4],pll_was[11];
    uint16_t id;
    uint8_t detail;                             // The register, supply or step that failed
};

static inline bool cam_pmic_read(struct coral_cam *c,uint8_t reg,uint8_t *v)
{
    static const uint8_t only[]={CAM_PMIC};
    c->wire.allowed=only;
    c->wire.count=1;
    for (unsigned i=0;i<3;i++) {
        if (coral_wire(&c->wire,&c->io->io,CAM_PMIC_SDA,CAM_PMIC_SCL,CAM_PMIC,&reg,1,v,1)==WIRE_OK) return true;
        c->io->io.pause(3000);
    }
    c->detail=reg;
    return false;
}
// Bits of one register, read back. Only voltages and switches of the supplies.
static inline bool cam_pmic_set(struct coral_cam *c,uint8_t reg,uint8_t mask,uint8_t value)
{
    uint8_t old,back,out[2]={reg,0};
    if (!((reg>=0x10 && reg<=0x14) || (reg>=0x20 && reg<=0x2e) || reg==0x31 || reg==0x33) || !cam_pmic_read(c,reg,&old)) return false;
    out[1]=(uint8_t)((old&~mask)|(value&mask));
    if (out[1]==old) return true;
    for (unsigned i=0;i<3;i++) {
        if (coral_wire(&c->wire,&c->io->io,CAM_PMIC_SDA,CAM_PMIC_SCL,CAM_PMIC,out,2,NULL,0)==WIRE_OK) break;
        c->io->io.pause(3000);
    }
    if (cam_pmic_read(c,reg,&back) && back==out[1]) return true;
    c->detail=reg;
    return false;
}
static inline enum coral_cam_code cam_pmic_up(struct coral_cam *c)
{
    c->enable=(struct coral_pins){.io=&c->io->io};
    if (!coral_pin_keep(&c->enable,CAM_PMIC_ENABLE)) return CAM_PMIC_SILENT;
    c->pmic_on=true;
    coral_pin_set(&c->enable,0,PIN_OUT|PIN_UP,true);
    c->io->io.pause(5000);
    return cam_pmic_read(c,CAM_PMIC_ID,&c->pmic_id) && c->pmic_id && c->pmic_id!=0xff ? CAM_OK : CAM_PMIC_SILENT;
}

static inline enum coral_cam_code cam_rail(struct coral_cam *c,const struct coral_cam_rail *r,bool on)
{
    uint8_t reg=coral_cam_enable(r->number),bit=coral_cam_bit(r->number),v;
    c->detail=r->number;
    if (!on) {
        if (!(c->rails_on>>r->number&1)) return CAM_OK;
        if (!cam_pmic_set(c,reg,bit,0)) return CAM_NOT_BACK;
        c->rails_on&=~(1u<<r->number);
        return CAM_OK;
    }
    int code=coral_cam_code(r);
    if (code<0) return CAM_VOLTAGE;
    if (!cam_pmic_read(c,reg,&v)) return CAM_PMIC_SILENT;
    if (v&bit) return CAM_RAIL_IN_USE;          // Somebody else's: neither its voltage nor its end is ours
    // The voltage first, and only one that reads back is turned on.
    if (!cam_pmic_set(c,coral_cam_select(r->number),r->number==CAM_BUCK ? 0xff : 0x7f,(uint8_t)code)) return CAM_PMIC_WRITE;
    c->rails_on|=1u<<r->number;
    if (!cam_pmic_set(c,reg,bit,bit)) return CAM_PMIC_WRITE;
    c->io->io.pause(1000);
    return CAM_OK;
}

static const uint8_t cam_gpio_regs[5]={PG_VIN,PG_PULL,PG_OUT,PG_MODE,PG_EN};
static inline bool cam_gpio_put(struct coral_cam *c,uint8_t reg,uint8_t v)
{
    uint8_t back;
    c->detail=reg;
    if (c->io->gpio_read(c->wiring->reset,reg,&back) && back==v) return true;
    return c->io->gpio_write(c->wiring->reset,reg,v) && c->io->gpio_read(c->wiring->reset,reg,&back) && back==v;
}
// The reset line as an output, low: the camera is held.
static inline enum coral_cam_code cam_reset_take(struct coral_cam *c)
{
    uint8_t type,kind,*f=c->gpio_found;
    unsigned n=c->wiring->reset;
    if (!c->io->gpio_read(n,PG_TYPE,&type) || type!=0x10 || !c->io->gpio_read(n,PG_TYPE+1,&kind) || (kind!=0x10 && kind!=0x11))
        return CAM_NO_RESET;
    for (unsigned i=0;i<5;i++) if (!c->io->gpio_read(n,cam_gpio_regs[i],&f[i])) return CAM_NO_RESET;
    c->gpio_taken=true;
    // The rear two are said to use supply 1, no pull. The front one's is as found.
    if ((n!=6 && !cam_gpio_put(c,PG_VIN,(uint8_t)((f[0]&~7)|1))) || !cam_gpio_put(c,PG_PULL,(uint8_t)((f[1]&~7)|5)) ||
        !cam_gpio_put(c,PG_OUT,0) || !cam_gpio_put(c,PG_MODE,(uint8_t)((f[3]&~3)|1)) || !cam_gpio_put(c,PG_EN,(uint8_t)(f[4]|0x80)))
        return CAM_NO_RESET;
    return CAM_OK;
}

static inline bool cam_until(struct coral_cam *c,uint32_t at,uint32_t mask,uint32_t want)
{
    for (unsigned i=0;i<100;i++) {
        if ((c->io->io.read(at)&mask)==want) return true;
        c->io->io.pause(10);
    }
    return false;
}
// The camera's master clock, the 24 MHz its tables count on: PLL2 at 960 MHz, over
// ten and over four. The PLL's numbers are Linux's for SM8150 (camcc-sm8150.c).
static const uint8_t cam_pll_regs[11]={0,4,8,0x0c,0x10,0x14,0x18,0x1c,0x20,0x24,CAM_PLL_RUN};
static inline bool cam_pll_up(struct coral_cam *c)
{
    static const uint32_t want[11]={0,0x32,0,0x100,0x10000807,0x11,0x04300142,0x04000400,0x4000,0,0};
    const struct coral_io *io=&c->io->io;
    const uint32_t at=CAM_CC+CAM_PLL2;
    uint32_t mode=io->read(at);
    if (mode&1) return mode>>31 && io->read(at+4)==want[1] && !io->read(at+8);     // On already. Good at the same rate
    for (unsigned i=0;i<11;i++) c->pll_was[i]=io->read(at+cam_pll_regs[i]);
    c->pll_on=true;
    io->write(at,mode&~7u);
    for (unsigned i=1;i<11;i++) io->write(at+cam_pll_regs[i],want[i]);
    io->write(at,io->read(at)|2);
    io->pause(2);
    io->write(at,io->read(at)|4);
    io->write(at+CAM_PLL_RUN,1);
    if (!cam_until(c,at,1u<<31,1u<<31)) return false;
    io->write(at+0x0c,want[3]|0xf);
    io->write(at,io->read(at)|1);
    return true;
}
static inline void cam_pll_down(struct coral_cam *c)
{
    const struct coral_io *io=&c->io->io;
    const uint32_t at=CAM_CC+CAM_PLL2;
    if (!c->pll_on) return;
    io->write(at,io->read(at)&~1u);
    io->write(at+0x0c,io->read(at+0x0c)&~0xfu);
    io->write(at,io->read(at)&~6u);
    for (unsigned i=1;i<11;i++) io->write(at+cam_pll_regs[i],c->pll_was[i]);
    io->write(at,c->pll_was[0]);
    c->pll_on=false;
}
static inline enum coral_cam_code cam_clock(struct coral_cam *c,bool on)
{
    const struct coral_io *io=&c->io->io;
    uint32_t rcg=CAM_CC+CAM_MCLK+0x20*c->wiring->clock,branch=rcg+0x18;
    if (!on) {
        if (!c->clock_on) return CAM_OK;
        coral_pins_back(&c->mclk);
        io->write(branch,io->read(branch)&~1u);
        bool ok=cam_until(c,branch,1u<<31,1u<<31);
        for (unsigned i=0;i<4;i++) io->write(rcg+4+4*i,c->rcg[i]);
        io->write(rcg,io->read(rcg)|1);
        ok&=cam_until(c,rcg,1,0);
        if (ok) cam_pll_down(c);
        c->clock_on=!ok;
        return ok ? CAM_OK : CAM_NOT_BACK;
    }
    if (io->read(branch)&1) return CAM_CLOCK_IN_USE;
    for (unsigned i=0;i<4;i++) c->rcg[i]=io->read(rcg+4+4*i);
    c->mclk=(struct coral_pins){.io=io};
    if (!coral_pin_keep(&c->mclk,c->wiring->clock_pin)) return CAM_NO_CLOCK;
    c->clock_on=true;
    if (!cam_pll_up(c)) return CAM_NO_CLOCK;
    io->write(rcg+8,1);                                     // M, not N-M, not N
    io->write(rcg+0x0c,0xfc);
    io->write(rcg+0x10,0xfb);
    io->write(rcg+4,(c->rcg[0]&~0x371fu)|2u<<12|5u<<8|19);
    io->write(rcg,io->read(rcg)|1);
    if (!cam_until(c,rcg,1,0)) return CAM_NO_CLOCK;
    io->write(branch,io->read(branch)|1);
    if (!cam_until(c,branch,1u<<31,0)) return CAM_NO_CLOCK;
    io->write(c->mclk.at[0],(c->mclk.cfg[0]&~(uint32_t)PIN_MASK)|1u<<2|PIN_4MA);
    return CAM_OK;
}
static inline enum coral_cam_code cam_domain(struct coral_cam *c,bool on)
{
    const struct coral_io *io=&c->io->io;
    bool ok=true;
    if (!on) {
        if (c->domain_on) {
            io->write(CAM_CC+CAM_GDSC,(io->read(CAM_CC+CAM_GDSC)&~1u)|(c->gdsc&1));
            ok=!(c->gdsc&1) || cam_until(c,CAM_CC+CAM_GDSC,1u<<31,0);
            c->domain_on=false;
        }
        if (c->bus_on) {
            io->write(CAM_GCC_XO,c->xo);
            io->write(CAM_GCC_AHB,c->ahb);
            c->bus_on=false;
        }
        return ok ? CAM_OK : CAM_NOT_BACK;
    }
    c->ahb=io->read(CAM_GCC_AHB);
    c->xo=io->read(CAM_GCC_XO);
    c->bus_on=true;
    io->write(CAM_GCC_AHB,c->ahb|1);
    io->write(CAM_GCC_XO,c->xo|1);
    if (!cam_until(c,CAM_GCC_AHB,1,1) || !cam_until(c,CAM_GCC_XO,1,1)) return CAM_NO_BUS_CLOCK;
    c->gdsc=io->read(CAM_CC+CAM_GDSC);
    c->domain_on=true;
    if (c->gdsc&1) io->write(CAM_CC+CAM_GDSC,c->gdsc&~1u);
    return cam_until(c,CAM_CC+CAM_GDSC,1u<<31,1u<<31) ? CAM_OK : CAM_NO_DOMAIN;
}

static inline enum coral_cam_code cam_step(struct coral_cam *c,const struct coral_cam_step *s,bool up)
{
    enum coral_cam_code e=CAM_UNKNOWN;
    if (!s->kind) e=cam_clock(c,up);
    else if (s->kind==8) e=!up && !c->gpio_taken ? CAM_OK : cam_gpio_put(c,PG_OUT,s->on ? 0x80 : 0) ? CAM_OK : CAM_NO_RESET;
    else for (unsigned i=0;i<8;i++) if (c->wiring->supply[i].kind==s->kind) e=cam_rail(c,&c->wiring->supply[i].rail,up);
    if (s->ms) c->io->io.pause(1000u*s->ms);
    return e;
}

// Everything back, in the order the phone's own files have for it, whatever
// went wrong before. The first thing that does not go back is said.
static inline enum coral_cam_code cam_down(struct coral_cam *c,const struct coral_cam_table *t)
{
    bool bad=false;
    uint8_t first=0;
#define CAM_BACK(x) do { if ((x) && !bad) { bad=true; first=c->detail; } } while (0)
    for (unsigned i=0;t && i<t->downs;i++) CAM_BACK(cam_step(c,&t->down[i],false));
    if (c->wiring) CAM_BACK(cam_clock(c,false));
    for (unsigned i=0;c->wiring && i<8;i++)
        if (c->wiring->supply[i].kind) CAM_BACK(cam_rail(c,&c->wiring->supply[i].rail,false));
    if (c->gpio_taken) for (unsigned i=5;i--;) CAM_BACK(!cam_gpio_put(c,cam_gpio_regs[i],c->gpio_found[i]));
    c->gpio_taken=false;
    CAM_BACK(cam_domain(c,false));
    if (c->pmic_on) coral_pins_back(&c->enable);
    c->pmic_on=false;
#undef CAM_BACK
    if (bad) c->detail=first;
    return bad ? CAM_NOT_BACK : CAM_OK;
}

// The regulator alone: is it there. No supply is touched.
static inline enum coral_cam_code coral_cam_pmic(struct coral_cam *c,const struct coral_cam_io *io,uint8_t enabled[5])
{
    *c=(struct coral_cam){.io=io};
    enum coral_cam_code e=cam_pmic_up(c);
    for (unsigned i=0;!e && i<5;i++) if (!cam_pmic_read(c,(uint8_t)(0x10+i),&enabled[i])) e=CAM_PMIC_SILENT;
    enum coral_cam_code back=cam_down(c,NULL);
    return e ? e : back;
}

// One camera from the first supply to its id. It stays on.
static inline enum coral_cam_code coral_cam_on(struct coral_cam *c,const struct coral_cam_io *io,const struct coral_cam_table *t)
{
    *c=(struct coral_cam){.io=io};
    for (unsigned i=0;i<sizeof(coral_cams)/sizeof(coral_cams[0]);i++) if (coral_cams[i].id==t->id) c->wiring=&coral_cams[i];
    // An unknown step or a voltage out of range stops this before anything is touched.
    if (!c->wiring || !t->ups || t->ups>12 || t->downs>12) return CAM_UNKNOWN;
    for (unsigned i=0;i<t->ups;i++) {
        bool known=!t->up[i].kind || t->up[i].kind==8;
        for (unsigned j=0;j<8;j++) if (t->up[i].kind && c->wiring->supply[j].kind==t->up[i].kind) {
            known=true;
            if (coral_cam_code(&c->wiring->supply[j].rail)<0) return CAM_VOLTAGE;
        }
        if (!known) return CAM_UNKNOWN;
    }
    enum coral_cam_code e=cam_pmic_up(c);
    if (!e) e=cam_reset_take(c);
    if (!e) e=cam_domain(c,true);
    for (unsigned i=0;!e && i<t->ups;i++) e=cam_step(c,&t->up[i],true);
    if (!e) {
        const uint8_t at[2]={(uint8_t)(t->id_at>>8),(uint8_t)t->id_at};
        uint8_t in[2]={0};
        enum coral_wire_code w=WIRE_NO_ANSWER;
        c->io->io.pause(10000);
        c->wire.allowed=&t->address;
        c->wire.count=t->address==0x10 || t->address==0x1a;
        for (unsigned i=0;w && w!=WIRE_REFUSED && i<3;i++) {
            w=coral_wire(&c->wire,&c->io->io,c->wiring->sda,c->wiring->scl,t->address,at,2,in,2);
            if (w) c->io->io.pause(5000);
        }
        c->detail=(uint8_t)w;
        c->id=(uint16_t)(in[0]<<8|in[1]);
        e=w ? CAM_SENSOR_SILENT : c->id!=t->id ? CAM_WRONG_ID : CAM_OK;
    }
    return e;
}
// Write to the camera that is on, one or two bytes.
static inline bool coral_cam_write(struct coral_cam *c,const struct coral_cam_table *t,uint16_t at,uint16_t value,unsigned bytes)
{
    const uint8_t out[4]={(uint8_t)(at>>8),(uint8_t)at,(uint8_t)(bytes==2 ? value>>8 : value),(uint8_t)value};
    c->wire.allowed=&t->address;
    c->wire.count=t->address==0x10 || t->address==0x1a;
    for (unsigned i=0;i<3;i++) {
        if (coral_wire(&c->wire,&c->io->io,c->wiring->sda,c->wiring->scl,t->address,out,2+bytes,NULL,0)==WIRE_OK) return true;
        c->io->io.pause(1000);
    }
    return false;
}
static inline bool coral_cam_writes(struct coral_cam *c,const struct coral_cam_table *t,const struct coral_cam_write *w,unsigned count)
{
    for (unsigned i=0;i<count;i++) {
        if (!coral_cam_write(c,t,w[i].at,w[i].value,w[i].bytes==2 ? 2 : 1)) return false;
        if (w[i].us) c->io->io.pause(w[i].us);
    }
    return true;
}
// From one of its ways to read out to another while it sleeps: only what differs.
static inline bool coral_cam_change(struct coral_cam *c,const struct coral_cam_table *t,const struct coral_cam_mode *from,const struct coral_cam_mode *to)
{
    for (unsigned i=0;i<to->count;i++) {
        const struct coral_cam_write *w=&to->writes[i];
        bool has=false;
        for (unsigned j=0;j<from->count;j++) if (from->writes[j].at==w->at) has=from->writes[j].value==w->value && from->writes[j].bytes==w->bytes;
        if (!has && !coral_cam_writes(c,t,w,1)) return false;
    }
    return true;
}
// To its id and back.
static inline enum coral_cam_code coral_cam_identify(struct coral_cam *c,const struct coral_cam_io *io,const struct coral_cam_table *t)
{
    enum coral_cam_code e=coral_cam_on(c,io,t),back;
    if (!c->wiring || e==CAM_UNKNOWN || (e==CAM_VOLTAGE && !c->pmic_on)) return e;
    uint8_t detail=c->detail;
    back=cam_down(c,t);
    if (!back) c->detail=detail;
    return back ? back : e;
}
