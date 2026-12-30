// SPDX-License-Identifier: MIT
// coral_chips.h against chips made of numbers: two amplifiers that count every
// byte written to them, and a microphone chip that takes SPI edge by edge.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../drivers/coral_chips.h"

enum { GOOD, GONE, OTHER, HELD, SWITCHED_ON, FAULTS };
static unsigned fault,pauses;
static struct { uint32_t at,value,first; } reg[32];
static unsigned regs;
static uint32_t *word(uint32_t at)
{
    for (unsigned i=0;i<regs;i++) if (reg[i].at==at) return &reg[i].value;
    assert(regs<32);
    uint32_t v=at&4 ? 2 : 0x1c5;
    reg[regs]=(typeof(reg[0])){at,v,v};
    return &reg[regs++].value;
}
static bool driven_low(unsigned pin) { return *word(coral_pin(pin))&PIN_OUT && !(*word(coral_pin(pin)+4)&2); }
static bool driven_high(unsigned pin) { return *word(coral_pin(pin))&PIN_OUT && *word(coral_pin(pin)+4)&2; }

// ---- I2C, as the amplifiers see it -------------------------------------------
static struct { bool pull,sda,scl,talking,reading,mine; unsigned bit,byte,written; uint8_t shift,address,at[4],out; } b;
static uint32_t amp_value(void)
{
    uint32_t at=(uint32_t)b.at[0]<<24|(uint32_t)b.at[1]<<16|(uint32_t)b.at[2]<<8|b.at[3];
    switch (at) {
    case AMP_REG_ID: return fault==OTHER ? 0x35a40 : 0x35a36;
    case AMP_REG_REV: return 0xb000;
    case AMP_REG_OTP: return 0x00120000;
    case AMP_REG_POWER1: return fault==SWITCHED_ON;
    case AMP_REG_POWER2: return 0;
    case AMP_REG_INT1: return 0;
    }
    assert(!"a register that is asked for");
    return 0;
}
static void edge(void)
{
    bool sda=!driven_low(AMP_SDA),scl=!driven_low(AMP_SCL);
    if (scl && b.scl && sda!=b.sda && !b.pull) { b.talking=!sda; b.bit=b.byte=0; b.reading=false; }
    else if (b.talking && scl && !b.scl) {
        if (b.bit<8 && !(b.reading && b.byte)) b.shift=(uint8_t)(b.shift<<1|sda);
        if (b.bit==8 && b.reading && b.byte>1 && sda) b.mine=false;
        b.bit++;
    } else if (b.talking && !scl && b.scl) {
        if (b.bit==8 && !(b.reading && b.byte)) {
            if (!b.byte) {
                b.address=b.shift>>1;
                b.reading=b.shift&1;
                assert(b.address==0x40 || b.address==0x41);
                b.mine=fault!=GONE && driven_high(b.address==0x41 ? 35 : 148);
                if (!b.reading) b.written=0;
                b.out=0;
            } else { assert(b.written<4); b.at[b.written++]=b.shift; }      // A number, never a value behind it
            b.byte++;
            b.pull=b.mine;
        } else if (b.bit==8) { b.pull=false; b.byte++; }
        else if (b.bit==9) {
            b.bit=0;
            b.pull=false;
            if (b.reading && b.mine) { b.shift=(uint8_t)(amp_value()>>(24-8*(b.out++&3))); b.pull=!(b.shift&0x80); }
        } else if (b.reading && b.byte && b.mine) b.pull=!(b.shift>>(7-b.bit)&1);
    }
    b.sda=sda;
    b.scl=scl;
}

// ---- SPI, as the microphones' chip sees it -------------------------------------
static struct { bool clock,out,booted; unsigned bits; uint32_t address,answer; } e;
static unsigned reset_at,valid_at;
static void ear_pins(void)
{
    bool clock=driven_high(EAR_CLOCK),chosen=driven_low(EAR_SELECT);
    if (driven_low(EAR_RESET)) { e.booted=false; reset_at=0; }
    else if (driven_high(EAR_RESET) && !reset_at) { assert(!driven_high(EAR_POWER_VALID)); reset_at=pauses; }
    if (driven_low(EAR_POWER_VALID)) valid_at=0;
    else if (driven_high(EAR_POWER_VALID) && reset_at && !valid_at) { assert(pauses-reset_at>=3000); valid_at=pauses; }
    if (reset_at && valid_at && pauses-valid_at>=20000) e.booted=fault!=GONE;
    if (!chosen) e.bits=0;
    else if (clock && !e.clock) {                           // It puts its bit out as the clock rises
        if (e.bits==128) e.answer=e.address==EAR_REG_ID ? 0x8508a001 : e.address==EAR_REG_ROM ? 0x24 : e.address==EAR_REG_STATUS ? 3 : 0;
        e.out=e.bits>=128 && e.answer>>(159-e.bits)&1;
    } else if (!clock && e.clock) {                         // and takes ours as it falls
        bool in=driven_high(EAR_MOSI);
        if (e.bits<32) e.address=(e.address<<1|in);
        else assert(!in);
        if (e.bits==31) { assert(e.address>>31); e.address=e.address<<1; }
        e.bits++;
    }
    e.clock=clock;
}

static uint32_t rd(uint32_t at)
{
    uint32_t latch=at&4 ? *word(at)&2 : 0;
    if (at==coral_pin(AMP_SDA)+4) return latch|(!driven_low(AMP_SDA) && !b.pull && fault!=HELD);
    if (at==coral_pin(AMP_SCL)+4) return latch|!driven_low(AMP_SCL);
    if (at==coral_pin(EAR_MISO)+4) return latch|(e.booted ? e.out : fault!=GONE);
    return *word(at);
}
static void wr(uint32_t at,uint32_t v)
{
    *word(at)=v;
    if (at==coral_pin(AMP_SDA) || at==coral_pin(AMP_SCL)) edge();
    if (!(at&4)) ear_pins();
}
static void nap(unsigned us) { pauses+=us; ear_pins(); }
static const struct coral_io io={rd,wr,nap};

static void fresh(void)
{
    regs=0;
    memset(&b,0,sizeof(b));
    memset(&e,0,sizeof(e));
    b.sda=b.scl=true;
    reset_at=valid_at=0;
    pauses=1;
}
static void as_found(void) { for (unsigned i=0;i<regs;i++) assert(reg[i].value==reg[i].first); }

int main(void)
{
    struct coral_amp_look a;
    for (fault=0;fault<FAULTS;fault++) for (unsigned i=0;i<2;i++) {
        fresh();
        bool ok=coral_amp_ask(&io,&coral_amps[i],&a);
        assert(ok==(fault==GOOD));
        assert(a.code==(fault==GONE ? WIRE_NO_ANSWER : fault==HELD ? WIRE_BUSY : WIRE_OK));
        if (ok) assert(a.id==AMP_ID && a.revision==0xb000 && a.otp==0x120000 && !a.power1 && !a.power2);
        assert(pauses>=5100);
        as_found();
        // The other amplifier's reset is not touched.
        for (unsigned j=0;j<regs;j++) assert(reg[j].at!=coral_pin(coral_amps[!i].reset));
    }
    struct coral_ear_look ear;
    fault=GOOD;
    fresh();
    assert(coral_ear_ask(&io,&ear) && ear.id==0x8508a001 && ear.rom==0x24 && ear.status==3);
    as_found();
    for (unsigned j=0;j<regs;j++) assert(reg[j].at!=coral_pin(35) && reg[j].at!=coral_pin(148));
    fault=GONE;                                             // A line that rests low
    fresh();
    assert(!coral_ear_ask(&io,&ear) && !ear.id);
    as_found();

    static const struct { uint8_t source,misc; enum coral_port what; } port[]={
        {0,0,PORT_EMPTY},{0,0x80,PORT_WET},{8,0x41,PORT_SETTLING},{0,0x29,PORT_FED},{8,0x49,PORT_DEVICE},{4,0x4b,PORT_DEVICE},
        {1,0x49,PORT_ANALOG},{2,0x49,PORT_ODD},{0,0x49,PORT_ODD},
    };
    for (unsigned i=0;i<sizeof(port)/sizeof(port[0]);i++) assert(coral_port_what(port[i].source,port[i].misc)==port[i].what);
    puts("CHIPS PASS");
}
