// SPDX-License-Identifier: MIT
// The RAM policy, its request words, the database lookup, the traffic meter
// on a model, and the two lines of frame timing.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../drivers/coral_ram.h"
#include "../drivers/coral_meter.h"

static uint32_t db[128];
static uint32_t dbread(uintptr_t m,unsigned off) { assert(m==(uintptr_t)db && off%4==0 && off<sizeof(db)); return db[off/4]; }
// Three managers, and one whose name only begins the same.
static void fill(void)
{
    static const uint32_t e[4][3]={{0x0030434d,0x50000,0},{0x00304853,0x5003c,8},{0x00564341,0x5000c,16},{0x0031434d,0x500e0,24}};
    static const uint32_t aux[4][2]={{2050000,16},{3910000,64|1u<<16},{1,11u<<16},{2050000,16}};
    memset(db,0,sizeof(db));
    db[0]=1; db[1]=0x0c0330db; db[2]=3; db[6]=5; db[7]=4u<<16|96;
    for (unsigned i=0;i<4;i++) {
        db[36+6*i]=e[i][0]; db[36+6*i+4]=e[i][1]; db[36+6*i+5]=e[i][2]<<16|8;
        db[36+24+2*i]=aux[i][0]; db[36+24+2*i+1]=aux[i][1];
    }
}
static enum coral_db_result find(struct coral_ram_port *p) { return coral_ram_lookup((uintptr_t)db,sizeof(db),dbread,p); }

static void requests(void)
{
    struct coral_ram_port p;
    fill();
    assert(!find(&p) && p.ram.address==0x50000 && p.cache.address==0x5003c && p.keep==0x5000c);
    uint32_t a[3],d[3],before=0;
    for (unsigned s=0;s<CORAL_RAM_STEPS;s++) {
        coral_ram_message(&p,s,a,d);
        uint32_t peak=d[0]&16383;
        assert(d[0]>>29==3 && peak>before && peak<16383 && ((d[0]>>14)&16383)==(peak+3)/4);
        // The words carry what the step needs, and less than the next unit.
        assert((uint64_t)peak*2050000*4/16>=(uint64_t)coral_ram_step[s].ram<<20);
        assert((uint64_t)(peak-1)*2050000*4/16<(uint64_t)coral_ram_step[s].ram<<20);
        assert((d[1]&16383)<16383 && d[2]==(3u<<29|8));
        before=peak;
    }
    assert((d[0]&16383)==16328);        // 2092 MHz just fits the field
    static const struct { unsigned word; uint32_t value; enum coral_db_result want; } bad[]={
        {0,2,CORAL_DB_HEADER},{35,1,CORAL_DB_HEADER},{7,600u<<16|96,CORAL_DB_TABLE},{36,0,CORAL_DB_NOT_FOUND},
        {40,0x40000,CORAL_DB_ENTRY},{41,4,CORAL_DB_ENTRY},{41,0xfff8u<<16|8,CORAL_DB_ENTRY},{60,1000,CORAL_DB_ENTRY},
        {61,8,CORAL_DB_ENTRY},{62,1,CORAL_DB_ENTRY},{54,0x0030434d,CORAL_DB_ENTRY},
    };
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) {
        fill();
        db[bad[i].word]=bad[i].value;
        enum coral_db_result got=find(&p);
        if (got!=bad[i].want) { fprintf(stderr,"case %u: %d\n",i,got); abort(); }
        assert(!p.ram.address);
    }
}

static void policy(void)
{
    struct coral_ram r={0};
    // Boot, then a still picture falls once the wait is over and no sooner.
    assert(coral_ram_step[coral_ram_decide(&r,true,100,0,false,true,0)].ram==6881);
    for (unsigned i=0;i+1<CORAL_RAM_HOLD;i++) assert(r.step==coral_ram_decide(&r,true,100,0,false,false,0) && r.step==9);
    assert(coral_ram_decide(&r,true,100,0,false,false,0)==0);
    // A frame, a touch, neither, and a clock read just before either.
    assert(!coral_ram_lively(1000,0,0) && !coral_ram_lively(1000,750,0) && !coral_ram_lively(1000,0,750));
    assert(coral_ram_lively(1000,751,0) && coral_ram_lively(1000,0,751) && coral_ram_lively(1000,1001,0) && coral_ram_lively(1000,5,1000));
    // Frames alone hold Google's INTERACTION step.
    assert(coral_ram_step[coral_ram_decide(&r,true,300,0,true,false,0)].ram==2597);
    // A burst runs ahead of what was measured, but not past the step for it.
    r=(struct coral_ram){0};
    assert(coral_ram_step[coral_ram_decide(&r,true,2000,0,false,false,0)].ram==2597);
    assert(coral_ram_step[coral_ram_decide(&r,true,3000,0,false,false,0)].ram==3879);
    // The processors stop at 6881, only the GPU may go beyond.
    assert(coral_ram_step[coral_ram_decide(&r,true,30000,0,true,true,0)].ram==6881);
    assert(coral_ram_step[coral_ram_decide(&r,true,100,7980,true,false,0)].ram==7980);
    // It falls to the highest step wanted during the wait.
    for (unsigned i=0;i<CORAL_RAM_HOLD;i++) (void)coral_ram_decide(&r,true,i==5 ? 3500 : 100,0,false,false,0);
    assert(coral_ram_step[r.step].ram==5161);
    // No meter: never slow, fast while something moves.
    r=(struct coral_ram){0};
    assert(coral_ram_step[coral_ram_decide(&r,false,0,0,false,false,0)].ram==2597);
    assert(coral_ram_step[coral_ram_decide(&r,false,0,0,true,false,0)].ram==6881);
    // A program that waits for memory gets it fast although little of it moves, within the
    // processors' limit and under the GPU's wish, and the hold is the same as for the rest.
    r=(struct coral_ram){0};
    assert(coral_ram_step[coral_ram_decide(&r,true,400,0,true,false,6881)].ram==6881);
    assert(coral_ram_step[coral_ram_decide(&r,true,400,7980,true,false,6881)].ram==7980);
    r=(struct coral_ram){0};
    assert(coral_ram_step[coral_ram_decide(&r,true,400,0,true,false,7980)].ram==6881);
    assert(coral_ram_step[coral_ram_decide(&r,true,400,0,true,false,762)].ram==6881);
    for (unsigned i=0;i<CORAL_RAM_HOLD;i++) (void)coral_ram_decide(&r,true,400,0,true,false,762);
    assert(coral_ram_step[r.step].ram==2597);
    // The device tree's pairs, and a speed between two of them belongs to the upper one.
    assert(coral_ram_for_cpu(0,576000)==1720 && coral_ram_for_cpu(0,1113600)==2086 && coral_ram_for_cpu(0,1785600)==3879);
    assert(coral_ram_for_cpu(1,1286400)==3879 && coral_ram_for_cpu(1,1804800)==5931 && coral_ram_for_cpu(1,2419200)==6881);
    assert(coral_ram_for_cpu(2,1401600)==5161 && coral_ram_for_cpu(2,2841600)==7980 && coral_ram_for_cpu(2,300000)==762);
    for (unsigned b=0;b<2;b++) for (unsigned l=1;l<6;l++) assert(coral_ram_for_gpu(l,b)>=coral_ram_for_gpu(l-1,b));
    assert(coral_ram_for_gpu(5,0)==7980 && coral_ram_for_gpu(5,1)==6881 && !coral_ram_for_gpu(6,0) && !coral_ram_for_gpu(0,1));
}

// The meter only counts while it is on, and forgets when it is told to.
static uint32_t hw[0x80/4];
static bool stuck;
static uint32_t mread(unsigned off) { return hw[off/4]; }
static void mwrite(unsigned off,uint32_t v)
{
    if (off==METER_CLEAR && v==1) { assert(!(hw[METER_ON/4]&1)); memset(hw+METER_ZONE/4,0,16); }
    if (off==METER_WINDOW && stuck) return;
    hw[off/4]=v;
}
static void meter(void)
{
    const struct coral_ram_meter m={mread,mwrite};
    unsigned mib=1;
    assert(coral_ram_meter_start(&m) && hw[METER_ON/4]==1 && !hw[METER_IRQ/4] && hw[METER_WINDOW/4]==76800);
    assert(hw[METER_LOW/4]<hw[METER_MIDDLE/4] && hw[METER_MIDDLE/4]<hw[METER_HIGH/4]);
    assert(coral_ram_meter_read(&m,&mib) && !mib);
    hw[METER_ZONE/4+2]=coral_ram_units(4000)-1;
    hw[METER_ZONE/4]=5;
    assert(coral_ram_meter_read(&m,&mib) && mib>=3990 && mib<=4016 && hw[METER_ON/4]==1);
    assert(coral_ram_meter_read(&m,&mib) && !mib);
    hw[METER_ZONE/4+1]=UINT32_MAX;
    assert(!coral_ram_meter_read(&m,&mib));
    hw[METER_ZONE/4+1]=70000;
    assert(!coral_ram_meter_read(&m,&mib));
    memset(hw,0,sizeof(hw));
    stuck=true;
    assert(!coral_ram_meter_start(&m));
}

static void frames(void)
{
    struct coral_meter m={0};
    char a[CORAL_METER_LINE],b[CORAL_METER_LINE];
    uint64_t t=5000000;
    for (unsigned i=0;i<70;i++,t+=i==30 ? 50000 : 16667) {
        m.taken=t-9000; m.drawing=t-5000;
        coral_meter_frame(&m,t);
    }
    struct coral_meter_view v={.mhz=427,.busy=38,.ram=75u<<12|5,.skin=31};
    coral_meter_text(a,b,&m,&v);
    assert(!strcmp(a,"F58 MAX50 G4.0 C5.0") && !strcmp(b,"427 38% R2597 T1200 S31"));
    v=(struct coral_meter_view){.mhz=585,.busy=100,.l3=1613,.ram=954u<<12|11,.skin=42};
    coral_meter_text(a,b,&m,&v);
    assert(!strcmp(b,"585 100% R7980 T15264 L1613 S42"));   // The longest there is, 31 characters
    v=(struct coral_meter_view){.mhz=427,.busy=38,.ram=75u<<12|5,.skin=31};
    // A clock that ticks is no frame rate. The last answer stays.
    for (unsigned i=0;i<2;i++) coral_meter_frame(&m,t+=700000);
    unsigned kept=m.fps;
    for (unsigned i=0;i<9;i++) coral_meter_frame(&m,t+=700000);
    assert(kept>=58 && kept<=60 && m.fps==kept);
    v.ram|=3u<<24;
    coral_meter_text(a,b,&m,&v);
    assert(strstr(b,"T1200?"));
    v.ram=49u<<24|1;
    coral_meter_text(a,b,&m,&v);
    assert(!strcmp(b,"427 38% RAM E49 S31"));
    v=(struct coral_meter_view){.hz=90,.ma=450,.charge=3|3<<8,.panel=0};
    char c[CORAL_METER_LINE];
    coral_meter_power(c,&v);
    assert(!strcmp(c,"90HZ +450MA FAST U0"));
    v=(struct coral_meter_view){.hz=60,.ma=-1200,.charge=1,.panel=7,.usb=13};
    coral_meter_power(c,&v);
    assert(!strcmp(c,"E7 -1200MA NO CABLE U13") && strlen(c)<=27);
    m.fps=m.longest=m.wait_tenths=m.draw_tenths=UINT32_MAX;
    v=(struct coral_meter_view){.mhz=585,.busy=100,.ram=4095u<<12|11|3u<<24,.skin=-10};
    coral_meter_text(a,b,&m,&v);
    assert(strlen(a)<=27 && strlen(b)<=27);
}

int main(void)
{
    requests();
    policy();
    meter();
    frames();
    puts("RAM speed PASS");
}
