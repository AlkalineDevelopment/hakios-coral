// SPDX-License-Identifier: MIT
// Exercise the real FIFO driver against HakiOS's GENI model. The model's
// gauge is byte-addressed, so load the requested word at each repeated start.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uintptr_t vm_offset_t;
#include "geni_model.h"

#define _HAKIOS_LOG_H
#define HAKIOS_TIME_H
static void hakios_say(const char *fmt, ...) { (void)fmt; }
static unsigned waited;
static void spin_us(unsigned us) { waited+=us; assert(waited<100000); }
enum { GCC=0x100000, SOUTH=0x03d00000, PIN=SOUTH+98*4096,
       VOTE=GCC+0x5200c, BIT7CLK=1u<<17 };
static unsigned pins[2], lines[2], votes, dfs, halted, fail_mux, scl_bad;
static unsigned registers[256], pointers, vote_writes, pin_writes;

static uint32_t rd(vm_offset_t a)
{
    if (a==VOTE) return votes;
    if (a==GCC+0x179ac) return dfs;
    if (a==GCC+0x17994) return halted ? 0x80000000 : 0;
    if (a==GCC+0x17004) return 0;
    if (a==GCC+0x17008) return 0x80000002;
    if (a==PIN || a==PIN+4096) return pins[(a-PIN)/4096];
    if (a==PIN+4 || a==PIN+4100) return lines[(a-PIN)/4096];
    assert((votes&BIT7CLK) && !halted && a>=GENI_MODEL_BASE && a<GENI_MODEL_BASE+0x4000);
    if (scl_bad && a==GENI_MODEL_BASE+0x278) return 0;
    return geni_model_rd(a);
}

static void wr(vm_offset_t a, uint32_t v)
{
    if (a==VOTE) {
        vote_writes++;
        assert((votes^v)==BIT7CLK);
        votes=v;
        return;
    }
    if (a==PIN || a==PIN+4096) {
        ++pin_writes;
        assert((votes&BIT7CLK) && (v==4 || v==3));
        if (!(fail_mux && a==PIN+4096 && v==4)) pins[(a-PIN)/4096]=v;
        return;
    }
    assert((votes&BIT7CLK) && !halted && a>=GENI_MODEL_BASE && a<GENI_MODEL_BASE+0x4000);
    if (a==GENI_MODEL_BASE+0x600) {
        assert((pins[0]==4 || pins[0]==7) && (pins[1]==4 || pins[1]==7));
        assert(((v>>9)&127)==0x36);
        assert(*geni_reg(0x278)==0x503018);
        if (v>>27==1) {
            assert((v&4) && *geni_reg(0x26c)==1);
        } else {
            assert(v>>27==2 && !(v&4) && *geni_reg(0x270)==2);
            uint8_t at=geni.dev.at;
            geni.dev.reg[at]=(uint8_t)registers[at];
            geni.dev.reg[at+1]=(uint8_t)(registers[at]>>8);
        }
    }
    if (a==GENI_MODEL_BASE+0x700) {
        assert(v==0x21 || v==0 || v==0x06 || v==0x1a || v==0x1b || v==8 || v==9 || v==0x0a);
        pointers++;
    }
    geni_model_wr(a,v);
}

#include "../drivers/coral_gauge.h"

static struct coral_gauge_sample sample;
static void reset(void)
{
    geni_model_reset(GENI_SE_I2C);
    geni.dev.addr=0x36;
    pins[0]=pins[1]=3;
    lines[0]=lines[1]=1;
    votes=0x200003c0;
    dfs=0x21;
    halted=fail_mux=scl_bad=waited=pointers=vote_writes=pin_writes=0;
    memset(registers,0,sizeof(registers));
    registers[0x21]=0x4061;
    registers[0x1a]=51200;
    registers[0x1b]=31*256+128;
    registers[6]=93*256;
    *geni_reg(0x278)=0x44;
}

static void check(unsigned expected)
{
    struct coral_gauge_bus port={GCC,SOUTH,GENI_MODEL_BASE};
    unsigned before=votes, old0=pins[0], old1=pins[1];
    unsigned result=coral_gauge_poll(&port,&sample);
    if (result!=expected) fprintf(stderr,"expected %u, got %u detail %u\n",expected,result,sample.detail);
    assert(result==expected);
    assert(votes==before && pins[0]==old0 && pins[1]==old1);
    assert(!geni.dev.written && !geni.elsewhere && !geni.while_running && !geni.over_depth);
    if (!scl_bad) assert(*geni_reg(0x278)==0x44);
    if (result!=FG_OK) assert(!sample.mv && !sample.percent && !sample.centigrade100);
}

int main(void)
{
    reset(); check(FG_OK);
    assert(sample.mv==4000 && sample.centigrade100==3150 && sample.percent==93);
    assert(pointers==6 && geni.commands==12 && geni.stops==6);
    reset(); registers[0x21]=0x4011; registers[8]=0xfe00; registers[9]=46080;
    check(FG_OK); assert(sample.mv==3600 && sample.centigrade100==-200);
    reset(); registers[0x21]=0x1101; votes|=BIT7CLK;
    registers[8]=32*256+64; registers[9]=56320;
    check(FG_OK); assert(sample.mv==4400 && sample.centigrade100==3225);
    assert(!vote_writes && pointers==7 && sample.percent==93);
    // Android on this pack read -300312 uA for a raw 961 into the battery.
    reset(); registers[0x21]=0x1101; registers[8]=0x2000; registers[9]=46080; registers[0x0a]=961;
    check(FG_OK); assert(sample.ma==300);
    reset(); registers[0x21]=0x1101; registers[8]=0x2000; registers[9]=46080; registers[0x0a]=(uint16_t)-3200;
    check(FG_OK); assert(sample.ma==-1000);
    reset(); registers[0x21]=0x1105; check(FG_MODEL); assert(pointers==1);
    reset(); registers[0x21]=0x1111; check(FG_MODEL); assert(pointers==1);
    reset(); pins[0]=0x200; check(FG_PINS);
    reset(); pins[0]=pins[1]=7; check(FG_OK);
    assert(!pin_writes && pointers==6 && sample.mv==4000);
    reset(); pins[0]=pins[1]=7; votes|=BIT7CLK; geni.running=true; check(FG_BUSY);
    assert(!pin_writes && !vote_writes && !geni.commands);
    reset(); pins[0]=pins[1]=7; lines[1]=0; check(FG_LINES);
    assert(!pin_writes && !vote_writes && !geni.commands);
    for (unsigned i=0; i<1024; ++i) {
        if (i==0 || i==3 || i==4 || i==7) continue;
        reset(); pins[0]=7; pins[1]=i; check(FG_PINS);
        assert(!pin_writes && !vote_writes && !geni.commands);
    }
    reset(); lines[1]=0; check(FG_LINES);
    reset(); votes|=BIT7CLK; check(FG_OK); assert(!vote_writes);
    reset(); votes|=BIT7CLK; geni.running=true; check(FG_BUSY);
    assert(!vote_writes && !geni.writes && !geni.commands);
    reset(); votes|=BIT7CLK; *geni_reg(GENI_SE_GSI_EVENT_EN)=1; check(FG_BUSY);
    assert(!vote_writes && !geni.writes && !geni.commands);
    reset(); votes|=BIT7CLK; geni.dev.away=true; check(FG_READ); assert(!vote_writes);
    reset(); votes=UINT32_MAX; check(FG_VOTES); assert(!vote_writes);
    reset(); votes&=~0x40; check(FG_VOTES);
    reset(); dfs=0; check(FG_DFS);
    reset(); halted=1; check(FG_CLOCK); assert(!geni.reads && !geni.writes);
    reset(); geni.protocol=1; check(FG_PROTOCOL);
    reset(); geni.no_fifo=true; check(FG_FIFO);
    reset(); geni.s_running=true; check(FG_BUSY); assert(!geni.writes);
    reset(); scl_bad=1; check(FG_SETUP);
    reset(); fail_mux=1; check(FG_MUX); assert(!geni.commands);
    reset(); geni.dev.away=true; check(FG_READ);
    // Every failure leaves the bus ready for the sampler's second look.
    geni.dev.away=false; check(FG_OK); assert(sample.mv==4000);
    reset(); geni.dev.holds=true; check(FG_READ);
    geni.dev.holds=false; waited=0; check(FG_OK);
    reset(); lines[0]=0; check(FG_LINES); lines[0]=1; check(FG_OK);
    reset(); geni.short_by=1; check(FG_READ);
    reset(); geni.short_by=2; check(FG_READ);
    reset(); geni.bad_last=3; check(FG_READ);
    reset(); geni.dev.holds=true; check(FG_READ); assert(geni.cancels);
    reset(); registers[0x21]=0xffff; check(FG_MODEL); assert(pointers==1);
    reset(); registers[0]=2; check(FG_STATUS);
    reset(); registers[0]=8; check(FG_STATUS);
    reset(); registers[0x1b]=0x7fff; check(FG_RANGE); assert(sample.detail==0x1b);
    reset(); registers[0x1a]=0; check(FG_RANGE); assert(sample.detail==0x1a);
    reset(); registers[0x21]=0x1101; registers[8]=0x7fff; check(FG_RANGE); assert(sample.detail==8);
    reset(); registers[0x21]=0x1101; registers[8]=0x2000; registers[9]=0;
    check(FG_RANGE); assert(sample.detail==9);
    for (unsigned i=0;i<256;++i) {
        reset(); registers[6]=(100u<<8)|i; check(FG_OK); assert(sample.percent==100);
        reset(); registers[6]=(99u<<8)|i; check(FG_OK); assert(sample.percent==99);
    }
    reset(); registers[6]=101u<<8; check(FG_RANGE); assert(sample.detail==6);
    reset(); registers[6]=0xffff; check(FG_RANGE); assert(sample.detail==6);
    return 0;
}
