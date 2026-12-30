// SPDX-License-Identifier: MIT
// coral_camera.h against a phone made of numbers: the pins with what hangs on
// their I2C lines, seen edge by edge, the cameras' regulator, PM8150L's GPIOs
// and the camera's clocks. A camera answers only with every supply right, the
// clock at its pin and the reset let go.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../drivers/coral_lens.h"
#include "coral_camera_tables.h"

enum { GOOD, PMIC_GONE, PMIC_NO_WRITE, RAIL_TAKEN, SENSOR_GONE, OTHER_ID, BUS_LOW, CLOCK_STRETCHED, CLOCK_HELD, RESET_OF_OTHERS,
       RESET_ODD, DOMAIN_DEAD, CLOCK_TAKEN, CLOCK_DEAD, PLL_DEAD, PLL_ON, PLL_ODD, RAIL_STAYS, FAULTS };
static unsigned fault;
static const struct coral_cam_table *table;

// ---- registers -------------------------------------------------------------
static struct { uint32_t at,value,first; } reg[96];
static unsigned regs,laser,pauses;
static uint32_t *word(uint32_t at)
{
    for (unsigned i=0;i<regs;i++) if (reg[i].at==at) return &reg[i].value;
    assert(regs<96);
    reg[regs]=(typeof(reg[0])){at,at>>20==0x39 ? (at&4 ? 0 : 0x1801) : 0,0};
    reg[regs].first=reg[regs].value;
    return &reg[regs++].value;
}
static uint8_t pmic[256],pmic_first[256],gpio[13][256],gpio_first[13][256];

static bool rail_is(unsigned n,uint32_t uv)
{
    uint8_t v=pmic[coral_cam_select(n)]&(n==CAM_BUCK ? 0xff : 0x7f);
    uint32_t is=n<=3 ? 600000+12500u*v : n<=15 ? 800000+25000u*v : n==CAM_BUCK ? 500000+6250u*v : 2600000+12500u*v;
    // The switches as Linux has them, apart from the driver's: four LDOs a register from 0x10 on,
    // the converters in 0x14 alone.
    static const uint8_t at[18]={0,0x10,0x10,0x10,0x10,0x11,0x11,0x11,0x11,0x12,0x12,0x12,0x12,0x13,0x13,0x13,0x14,0x14};
    static const uint8_t bit[18]={0,2,8,32,128,2,8,32,128,2,8,32,128,2,8,32,2,8};
    return pmic[at[n]]&bit[n] && is==uv;
}
// The device tree's voltages again, written down apart from the driver's.
static bool powered(void)
{
    if (!rail_is(16,1350000) || !rail_is(17,3300000)) return false;
    if (table->id==0x520) return rail_is(11,1800000) && rail_is(10,2800000) && rail_is(3,1050000);
    return rail_is(5,1800000) && rail_is(1,1100000) && rail_is(12,2800000) && rail_is(6,2800000) &&
           (table->id==0x363 ? rail_is(14,2800000) && rail_is(15,1850000) : rail_is(13,2800000));
}
// What comes out of the clock's root, from what is written in it.
static unsigned hertz(uint32_t rcg)
{
    static const uint32_t pll=CAM_CC+0x2000;
    uint32_t cfg=*word(rcg+4),m=*word(rcg+8)&255,n=(~*word(rcg+0x0c)&255)+m,duty=~*word(rcg+0x10)&255;
    if ((cfg>>8&7)!=5 || (*word(pll)&7)!=7 || *word(pll+0x28)!=1 || !(*word(pll+0x0c)&15) || (cfg>>12&3)!=2 || !m || duty!=n) return 0;
    return (unsigned)(19200000ull*(*word(pll+4)&0xffff)*2/((cfg&31)+1)*m/n);
}
static bool alive(void)
{
    unsigned n=table->id==0x520 ? 0 : 2,pin=table->id==0x520 ? 13 : 15,line=table->id==0x363 ? 9 : table->id==0x481 ? 7 : 6;
    uint32_t cc=CAM_CC+CAM_MCLK+0x20*n;
    return powered() && fault!=SENSOR_GONE && *word(CAM_CC+CAM_GDSC)>>31 && *word(cc+0x18)&1 && hertz(cc)==24000000 &&
           (*word(coral_pin(pin))&PIN_MASK)==(1<<2|PIN_4MA) && gpio[line][PG_EN]&0x80 && (gpio[line][PG_MODE]&3)==1 &&
           gpio[line][PG_OUT]==0x80;
}

// ---- the lines -------------------------------------------------------------
static struct bus {
    unsigned sda,scl;
    bool pull,last_sda,last_scl,talking,reading,mine;
    unsigned bit,byte,stretch;
    uint8_t shift,address,pointer[2],answer[2];
} buses[2];
static bool line(unsigned pin) { uint32_t c=*word(coral_pin(pin)); return !(c&PIN_OUT && !(*word(coral_pin(pin)+4)&2)); }
static void ack(struct bus *b,bool yes) { b->pull=yes; }
// The lens chip: busy for a while after every command, and what it was told.
static struct { uint32_t servo,steady,kind,focus,mix,rest,word; unsigned busy,told; bool dead; } lens;
static uint8_t lens_address(void) { return table->id==0x363 ? 0x3b : table->id==0x481 ? 0x3c : 0; }
static void lens_told(uint16_t reg)
{
    // A command while it is busy with the last one would be lost.
    assert(!lens.busy);
    uint32_t v=lens.word;
    switch (reg) {
    case 0xf010: lens.servo=v; break;
    case 0xf012: assert(lens.servo==7); lens.steady=v; break;
    case 0xf013: lens.kind=v; break;
    case 0xf01a: assert(lens.servo==7 && v>>16==(table->id==0x363 ? 2 : 3) && !(v&0xfc00)); lens.focus=v&0x3ff; break;
    case 0xf01c: lens.mix=v; break;
    case 0xf01f: lens.rest=v; break;
    default: assert(!"a register of the lens that is not ours");
    }
    lens.busy=3;
    lens.told++;
}
static uint8_t given(struct bus *b)
{
    if (b==&buses[1] && b->address==lens_address()) {
        assert((b->pointer[0]<<8|b->pointer[1])==0xf100);
        uint8_t at=b->answer[0]++;
        return at==3 && lens.busy ? lens.busy--,1 : 0;
    }
    if (b->address==CAM_PMIC) return b->pointer[0]==CAM_PMIC_ID ? 0x26 : pmic[b->pointer[0]];
    uint16_t id=fault==OTHER_ID ? 0x258 : table->id;
    assert((b->pointer[0]<<8|b->pointer[1])==table->id_at);
    return b->answer[0]++ ? (uint8_t)id : (uint8_t)(id>>8);
}
static uint8_t sensor[65536];
static unsigned sensor_writes;                               // 0: none is allowed
static void byte_in(struct bus *b)
{
    if (!b->byte) {
        b->address=b->shift>>1;
        b->reading=b->shift&1;
        laser+=b->address==0x64 || b->address==0x65;
        b->mine=b==&buses[0] ? b->address==CAM_PMIC && fault!=PMIC_GONE && *word(coral_pin(CAM_PMIC_ENABLE)+4)==2 :
                               (b->address==table->address && alive()) ||
                               (b->address==lens_address() && b->address && powered() && !lens.dead);
        b->answer[0]=0;
    } else if (b->mine && !b->reading) {
        if (b->byte<=(b==&buses[0] ? 1u : 2u)) b->pointer[b->byte-1]=b->shift;
        else if (b==&buses[1] && b->address==lens_address()) {
            lens.word=lens.word<<8|b->shift;
            if (b->byte==6) lens_told((uint16_t)(b->pointer[0]<<8|b->pointer[1]));
            assert(b->byte<=6);
        } else if (b==&buses[1]) {
            assert(sensor_writes);          // Finding a camera only ever reads it
            sensor[b->pointer[0]<<8|b->pointer[1]]=b->shift;
            sensor_writes++;
        } else {
            uint8_t at=b->pointer[0];
            assert((at>=0x10 && at<=0x14) || (at>=0x20 && at<=0x2e) || at==0x31 || at==0x33);
            if (fault!=PMIC_NO_WRITE && !(fault==RAIL_STAYS && at==0x10 && !(b->shift&2))) pmic[at]=b->shift;
        }
    }
    b->byte++;
    ack(b,b->mine);
}
static void edge(struct bus *b)
{
    bool sda=line(b->sda),scl=line(b->scl);
    if (scl && b->last_scl && sda!=b->last_sda && !b->pull) {       // Start and stop
        b->talking=!sda;
        b->bit=b->byte=0;
        b->reading=false;
    } else if (b->talking && scl && !b->last_scl) {
        if (b->bit<8 && (!b->reading || !b->byte)) b->shift=(uint8_t)(b->shift<<1|sda);
        if (b->bit==8 && b->reading && b->byte>1 && sda) b->mine=false;     // Not acknowledged: the end
        b->bit++;
        if (fault==CLOCK_STRETCHED && b->bit==9) b->stretch=20;
        if (fault==CLOCK_HELD) b->stretch=1u<<30;
    } else if (b->talking && !scl && b->last_scl) {
        if (b->bit==8 && !(b->reading && b->byte)) byte_in(b);
        else if (b->bit==8) { b->pull=false; b->byte++; }
        else if (b->bit==9) {
            b->bit=0;
            b->pull=false;
            if (b->reading && b->mine) { b->shift=given(b); b->pull=!(b->shift&0x80); }
        } else if (b->reading && b->byte && b->mine) b->pull=!(b->shift>>(7-b->bit)&1);
    }
    b->last_sda=sda;
    b->last_scl=scl;
}

static uint32_t rd(uint32_t at)
{
    if (at>=CAM_CC) assert(*word(CAM_GCC_AHB)&1);           // Without its bus clock the phone would hang here
    for (unsigned i=0;i<2;i++) {
        struct bus *b=&buses[i];
        if (at==coral_pin(b->sda)+4) return line(b->sda) && !b->pull && fault!=BUS_LOW;
        if (at==coral_pin(b->scl)+4) { if (b->stretch) { b->stretch--; return 0; } return line(b->scl); }
    }
    return *word(at);
}
static void wr(uint32_t at,uint32_t v)
{
    uint32_t *w=word(at);
    if (at==CAM_CC+CAM_GDSC) v=(v&0x7fffffff)|(v&1 || fault==DOMAIN_DEAD ? 0 : 1u<<31);
    else if (at>=CAM_CC) {
        assert(*word(CAM_CC+CAM_GDSC)>>31 || fault);
        bool pll=at>=CAM_CC+0x2000 && at<CAM_CC+0x202c;
        assert(*word(CAM_GCC_AHB)&1 && (pll || (at>=CAM_CC+CAM_MCLK && at<CAM_CC+CAM_MCLK+0x60)));
        // Somebody else's is not touched, and this one only while no camera listens to it.
        if (pll) for (unsigned n=0;n<3;n++) assert(fault!=PLL_ON && fault!=PLL_ODD && !(*word(CAM_CC+CAM_MCLK+0x20*n+0x18)&1));
        if (at==CAM_CC+0x2028 && fault!=PLL_DEAD) *word(CAM_CC+0x2000)=(*word(CAM_CC+0x2000)&0x7fffffff)|((v&1)<<31);
        if (at==CAM_CC+0x2000) v=(v&0x7fffffff)|(*w&1u<<31);
        else if (!pll && (at&0x1f)==0x04) v&=~1u;                   // Taken at once
        if (!pll && (at&0x1f)==0x1c) v=(v&0x7fffffff)|(v&1 && fault!=CLOCK_DEAD ? 0 : 1u<<31);
    } else assert(at==CAM_GCC_AHB || at==CAM_GCC_XO || at>>20==0x39);
    *w=v;
    for (unsigned i=0;i<2;i++) if (at==coral_pin(buses[i].sda) || at==coral_pin(buses[i].scl)) edge(&buses[i]);
}
static void nap(unsigned us) { pauses+=us; }
static bool gr(unsigned n,uint8_t r,uint8_t *v)
{
    assert(n==(table->id==0x363 ? 9 : table->id==0x481 ? 7 : 6));
    *v=gpio[n][r];
    return true;
}
static bool gw(unsigned n,uint8_t r,uint8_t v)
{
    if (fault==RESET_OF_OTHERS) return false;
    // Never let go before the supplies are right.
    if (r==PG_OUT && v) assert(powered());
    gpio[n][r]=v;
    return true;
}
static const struct coral_cam_io io={{rd,wr,nap},gr,gw};

static void fresh(const struct coral_cam_table *t)
{
    table=t;
    regs=0;
    memset(buses,0,sizeof(buses));
    buses[0]=(struct bus){.sda=39,.scl=40,.last_sda=true,.last_scl=true};
    buses[1]=(struct bus){.sda=t->id==0x520 ? 19 : t->id==0x363 ? 31 : 33,.last_sda=true,.last_scl=true};
    buses[1].scl=buses[1].sda+1;
    for (unsigned i=0;i<256;i++) pmic[i]=(uint8_t)(i>=0x20 && i<0x30 ? 0x80 : 0);
    pmic[0x32]=0x3c;
    if (fault==RAIL_TAKEN) pmic[coral_cam_enable(1)]|=coral_cam_bit(1),pmic[coral_cam_enable(3)]|=coral_cam_bit(3);
    memcpy(pmic_first,pmic,sizeof(pmic));
    for (unsigned n=0;n<13;n++) {
        memset(gpio[n],0,256);
        gpio[n][4]=0x10;
        gpio[n][5]=fault==RESET_ODD ? 0x09 : 0x10;
        gpio[n][PG_PULL]=4;
        gpio[n][PG_VIN]=2;
    }
    memcpy(gpio_first,gpio,sizeof(gpio));
    uint32_t cc=CAM_CC+CAM_MCLK;
    *word(CAM_CC+CAM_GDSC)=0x28001;
    for (unsigned n=0;n<4;n++) { *word(cc+0x20*n)=0; *word(cc+0x20*n+4)=0x500; *word(cc+0x20*n+0x18)=1u<<31|(fault==CLOCK_TAKEN); }
    for (unsigned i=4;i<0x28;i+=4) *word(CAM_CC+0x2000+i)=0x1000*i;
    if (fault==PLL_ON || fault==PLL_ODD) {
        *word(CAM_CC+0x2000)=1u<<31|7;
        *word(CAM_CC+0x2004)=fault==PLL_ON ? 0x32 : 0x31;
        *word(CAM_CC+0x2008)=0;
        *word(CAM_CC+0x200c)=0x10f;
        *word(CAM_CC+0x2028)=1;
    }
    for (unsigned i=0;i<regs;i++) reg[i].first=reg[i].value;
}
static void as_found(void)
{
    for (unsigned i=0;i<regs;i++) if (reg[i].value!=reg[i].first) { fprintf(stderr,"%08x %08x was %08x\n",reg[i].at,reg[i].value,reg[i].first); abort(); }
    assert(!memcmp(gpio,gpio_first,sizeof(gpio)) && !memcmp(pmic+0x10,pmic_first+0x10,5) && !laser);
}

int main(void)
{
    static const enum coral_cam_code want[FAULTS]={CAM_OK,CAM_PMIC_SILENT,CAM_PMIC_WRITE,CAM_RAIL_IN_USE,CAM_SENSOR_SILENT,CAM_WRONG_ID,
        CAM_PMIC_SILENT,CAM_OK,CAM_PMIC_SILENT,CAM_NO_RESET,CAM_NO_RESET,CAM_NO_DOMAIN,CAM_CLOCK_IN_USE,CAM_NO_CLOCK,
        CAM_NO_CLOCK,CAM_OK,CAM_NO_CLOCK,CAM_NOT_BACK};
    struct coral_cam c;
    assert(sizeof(coral_cam_tables)/sizeof(coral_cam_tables[0])==3);
    for (unsigned s=0;s<3;s++) for (fault=0;fault<FAULTS;fault++) {
        const struct coral_cam_table *t=&coral_cam_tables[s];
        if (fault==RAIL_STAYS && t->id==0x520) continue;    // Without LDO 1
        fresh(t);
        enum coral_cam_code e=coral_cam_identify(&c,&io,t);
        if (e!=want[fault]) fprintf(stderr,"%s fault %u: code %u, detail %x\n",t->name,fault,e,c.detail);
        assert(e==want[fault] && !laser);
        if (fault==RAIL_STAYS) { assert(c.detail==coral_cam_enable(1)); continue; }
        as_found();
        assert(!c.rails_on && (e!=CAM_OK || (c.id==t->id && c.pmic_id==0x26)));
    }
    // From one way to read out to another: only what differs is written, and then all is as the whole list has it.
    static const struct coral_cam_write four[]={{0x112,10,1,0},{0x900,1,1,0},{0x901,0x22,1,0},{0x3e10,1,1,0}},one[]={{0x112,10,1,0},{0x900,0,1,0},{0x901,0x11,1,0},{0x305,4,1,0}};
    const struct coral_cam_mode binned={.count=4,.writes=four},whole={.count=4,.writes=one};
    fault=GOOD;
    for (unsigned s=0;s<3;s++) {
        const struct coral_cam_table *t=&coral_cam_tables[s];
        fresh(t);
        assert(!coral_cam_on(&c,&io,t));
        sensor_writes=1;
        assert(coral_cam_writes(&c,t,four,4) && sensor_writes==5);
        assert(coral_cam_change(&c,t,&binned,&whole) && sensor_writes==8);
        for (unsigned i=0;i<4;i++) assert(sensor[one[i].at]==one[i].value);
        assert(coral_cam_change(&c,t,&whole,&binned) && sensor_writes==11);
        for (unsigned i=0;i<4;i++) assert(sensor[four[i].at]==four[i].value);
        sensor_writes=0;
        assert(!cam_down(&c,t));
        as_found();
    }
    // The lens: on and steady, moved, held at its ends, let go. The front camera has none.
    fault=GOOD;
    for (unsigned s=0;s<3;s++) for (unsigned dead=0;dead<2;dead++) {
        struct coral_lens l;
        memset(&lens,0,sizeof(lens));
        lens.dead=dead;
        lens.busy=20;                                       // Its firmware starts
        fresh(&coral_cam_tables[s]);
        assert(!coral_cam_on(&c,&io,table));
        bool on=coral_lens_on(&l,&c,table,100);
        assert(on==(s<2 && !dead));
        if (on) {
            assert(l.steady && lens.servo==7 && lens.steady==1 && lens.mix==1 && !lens.rest && lens.kind==2 && lens.focus==100 && l.at==100);
            assert(coral_lens_focus(&l,5000) && lens.focus==1023 && l.at==1023);
            assert(coral_lens_focus(&l,0) && !lens.focus);
            coral_lens_off(&l);
            assert(!lens.steady && !lens.mix && lens.servo==0x70000 && lens.rest==2);
        } else assert(!lens.told && !coral_lens_focus(&l,5));
        assert(!lens_words(&l,0xf100,1) && !lens_words(&l,0x8514,1));
        coral_lens_off(&l);
        assert(!cam_down(&c,table));
        as_found();
    }
    // The regulator alone: no supply is written.
    uint8_t on[5];
    for (fault=0;fault<3;fault++) {
        fresh(&coral_cam_tables[0]);
        assert(coral_cam_pmic(&c,&io,on)==(fault==PMIC_GONE ? CAM_PMIC_SILENT : CAM_OK));
        as_found();
        assert(!memcmp(pmic,pmic_first,sizeof(pmic)));
    }
    fault=GOOD;
    // Voltages: the ends of each kind, and what must be refused.
    static const struct { struct coral_cam_rail r; int code; } volts[]={
        {{1,1100000,1100000,1100000},40},{{3,1050000,1050000,1050000},36},{{15,1850000,1850000,1850000},42},
        {{CAM_BUCK,1350000,1350000,1350000},136},{{CAM_BOOST,3300000,3237500,4100000},56},
        {{1,1100001,0,~0u},-1},{{1,1200000,1100000,1100000},-1},{{1,2800000,0,~0u},-1},{{5,1800000,1900000,2000000},-1},
        {{5,4000000,0,~0u},-1},{{CAM_BUCK,1806250,0,~0u},-1},{{CAM_BOOST,2587500,0,~0u},-1},{{0,1800000,0,~0u},-1},{{18,1800000,0,~0u},-1},
        {{5,775000,0,~0u},-1},
    };
    for (unsigned i=0;i<sizeof(volts)/sizeof(volts[0]);i++) assert(coral_cam_code(&volts[i].r)==volts[i].code);
    for (unsigned i=0;i<3;i++) for (unsigned j=0;j<8;j++)
        assert(!coral_cams[i].supply[j].kind || coral_cam_code(&coral_cams[i].supply[j].rail)>=0);
    // A list that asks for a supply this camera has no wire for, or an unknown camera: nothing is touched.
    struct coral_cam_table odd=coral_cam_tables[2];
    odd.up[0].kind=6;
    fresh(&odd);
    assert(coral_cam_identify(&c,&io,&odd)==CAM_UNKNOWN);
    as_found();
    odd=coral_cam_tables[2];
    odd.id=0x999;
    assert(coral_cam_identify(&c,&io,&odd)==CAM_UNKNOWN);
    // The lasers' address, even if a table had it.
    odd=coral_cam_tables[2];
    odd.address=0x64;
    fresh(&odd);
    assert(coral_cam_identify(&c,&io,&odd)==CAM_SENSOR_SILENT && c.detail==WIRE_REFUSED && !laser);
    as_found();
    assert(!coral_pin(0) && !coral_pin(60) && !coral_pin(175));
    puts("CAMERA PASS");
}
