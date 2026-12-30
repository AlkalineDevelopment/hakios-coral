// SPDX-License-Identifier: MIT
// RAM speed on Pixel 4 XL. Original code. Facts from the phone's own files:
// the steps, the traffic meter and the GPU's needs from the factory device
// tree, the limits and hints from init.sm8150.power.rc and powerhint.json
// (TP1A.221005.002.B2), the request units from the live command database.
// Everything is in MiB/s. Plain arithmetic, tested on the host.
#pragma once
#include "coral_vrm.h"

enum { CORAL_RAM_STEPS=11 };
// Four bytes at 200, 300, 451, 547, 681, 768, 1017, 1353, 1555, 1804 and
// 2092 MHz, and what the shared cache in front of the RAM runs at with it.
// The pairs of the cache are this port's, its end points and hints Google's.
static const struct { uint16_t ram,cache; } coral_ram_step[CORAL_RAM_STEPS]={
    {762,2288},{1144,4577},{1720,4577},{2086,7110},{2597,9155},{2929,9155},
    {3879,9155},{5161,12298},{5931,12298},{6881,14236},{7980,15258}
};
enum {
    CORAL_RAM_CPU_MAX=6881,         // max_freq of cpu-llcc-ddr-bw
    CORAL_RAM_MOVING=2597,          // INTERACTION
    CORAL_RAM_LAUNCH=6881,          // LAUNCH, and the first part of the boot
    CORAL_RAM_IO_PERCENT=80,        // Traffic may fill this much of a step
    CORAL_RAM_AHEAD=250,            // Percent of a rise that is added on top
    CORAL_RAM_IDLE=500,             // Traffic that is not worth remembering
    CORAL_RAM_POLL_MS=20, CORAL_RAM_WINDOW_MS=4, CORAL_RAM_HOLD=20,     // 400 ms
    CORAL_RAM_MOVING_MS=250, CORAL_RAM_LAUNCH_MS=90000,
};

// Something moves, or is about to: a frame or a touch in the last quarter of a
// second. Before the touch counted, the first frame of a scroll was drawn at the
// speeds of a phone at rest, 38 ms of GPU work instead of 6. Another thread may
// have written either time after `now` was read.
static inline bool coral_ram_lively(uint64_t now,uint64_t frame,uint64_t touch)
{
    uint64_t last=frame>touch ? frame : touch;
    return last && (last>=now || now-last<CORAL_RAM_MOVING_MS);
}

static inline unsigned coral_ram_index(unsigned mib)
{
    unsigned i=0;
    while (i+1<CORAL_RAM_STEPS && coral_ram_step[i].ram<mib) ++i;
    return i;
}

// The bus step of each GPU level, 257 to 585 MHz, for both speed bins.
static inline unsigned coral_ram_for_gpu(unsigned level,unsigned bin)
{
    static const uint16_t need[2][6]={{0,1720,1720,2929,5931,7980},{0,1720,2086,2929,5931,6881}};
    return level<6 ? need[bin==1][level] : 0;
}

// What a program needs that waits for memory all the time and moves little of it, as an
// app's drawing thread does: an answer soon. Traffic does not show that. Google's own rule
// for it is the core-dev-table of qcom,cpu0/4-llcc-ddr-latmon in this phone's device tree,
// a step for each processor speed, where counters show the waiting. Here it holds while a
// finger is down, until the scroll ends and while an app starts, for processors that work.
// Until run 256 the RAM had 2597 there: Settings needed 10.4 of 11.1 ms for every frame.
enum { CORAL_RAM_WORKS=256 };       // Of 1024: a group of processors that is a quarter busy
static const struct { uint32_t khz; uint16_t ram; } coral_ram_cpu[2][9]={
    {{300000,762},{768000,1720},{1113600,2086},{1478400,2929},{1632000,3879}},
    {{300000,762},{710400,1720},{825600,2086},{1056000,2929},{1286400,3879},{1612800,5161},{1804800,5931},{2649600,6881},
     {3000000,7980}}
};
static inline unsigned coral_ram_for_cpu(unsigned group,unsigned khz)
{
    unsigned mib=0,g=group!=0;
    for (unsigned i=0;i<9 && coral_ram_cpu[g][i].khz;i++) {
        mib=coral_ram_cpu[g][i].ram;
        if (khz<=coral_ram_cpu[g][i].khz) break;
    }
    return mib;
}

struct coral_ram { unsigned last,held,wait,step; };

// One look. `peak` is the busiest window since the last one. A rise asks for
// more than was seen, up to the step that would do. A fall waits.
static inline unsigned coral_ram_decide(struct coral_ram *r,bool metered,unsigned peak,unsigned gpu,
                                        bool moving,bool launch,unsigned waiting)
{
    unsigned want=peak;
    if (peak>r->last && peak>CORAL_RAM_IDLE) {
        want+=(peak-r->last)*CORAL_RAM_AHEAD/100;
        unsigned most=coral_ram_step[coral_ram_index(peak*100/CORAL_RAM_IO_PERCENT)].ram*CORAL_RAM_IO_PERCENT/100;
        if (most<peak) most=peak;
        if (want>most) want=most;
    }
    r->last=peak;
    want=want*100/CORAL_RAM_IO_PERCENT;
    unsigned floor=launch ? CORAL_RAM_LAUNCH : moving ? CORAL_RAM_MOVING : 0;
    // Without a meter the processors get their ceiling while anything moves.
    if (!metered && moving) floor=CORAL_RAM_CPU_MAX;
    if (!metered && !moving && floor<CORAL_RAM_MOVING) floor=CORAL_RAM_MOVING;
    if (floor<waiting) floor=waiting;
    if (want<floor) want=floor;
    if (want>CORAL_RAM_CPU_MAX) want=CORAL_RAM_CPU_MAX;
    if (want<gpu) want=gpu;
    unsigned step=coral_ram_index(want);
    if (step>=r->step) { r->step=r->held=step; r->wait=0; return step; }
    // The highest step asked for during the wait is where it falls to.
    if (!r->wait || step>r->held) r->held=step;
    if (++r->wait<CORAL_RAM_HOLD) return r->step;
    r->step=r->held;
    r->wait=0;
    return r->step;
}

// ---- request -------------------------------------------------------------
// A bus clock manager's word: commit, valid, average and peak in its units.
struct coral_ram_unit { uint32_t address,unit; uint16_t width; };
struct coral_ram_port { struct coral_ram_unit ram,cache; uint32_t keep; };

static inline uint32_t coral_ram_word(const struct coral_ram_unit *u,unsigned mib,unsigned bus)
{
    uint64_t peak=(((uint64_t)mib<<20)*u->width/bus+u->unit-1)/u->unit;
    if (peak>16383) peak=16383;
    if (!peak) peak=1;
    return 3u<<29|(uint32_t)((peak+3)/4)<<14|(uint32_t)peak;    // Four channels share the average
}
static inline void coral_ram_message(const struct coral_ram_port *p,unsigned step,uint32_t address[3],uint32_t data[3])
{
    address[0]=p->ram.address;   data[0]=coral_ram_word(&p->ram,coral_ram_step[step].ram,4);
    address[1]=p->cache.address; data[1]=coral_ram_word(&p->cache,coral_ram_step[step].cache,16);
    address[2]=p->keep;          data[2]=3u<<29|8;              // ACV, on for the processors
}

// MC0, SH0 and ACV of the live database. Each exactly once, with the units
// this phone's firmware has. Anything else leaves the RAM alone.
static inline enum coral_db_result coral_ram_lookup(uintptr_t mapping,uint32_t bytes,coral_db_read reg,
                                                    struct coral_ram_port *out)
{
    *out=(struct coral_ram_port){0};
    if (!mapping || mapping%4 || bytes%4 || bytes<144 || bytes>0x20000 || mapping>UINTPTR_MAX-bytes)
        return CORAL_DB_LOCATION;
    if (reg(mapping,0)!=1 || reg(mapping,4)!=0x0c0330db || reg(mapping,140)&1) return CORAL_DB_HEADER;
    static const uint32_t name[3]={0x0030434d,0x00304853,0x00564341};   // "MC0", "SH0", "ACV"
    struct coral_ram_unit got[3]={{0}};
    for (unsigned i=0;i<8;i++) {
        uint32_t h=8+16*i,key=reg(mapping,h),layout=reg(mapping,h+4);
        unsigned kind=key&65535,count=layout>>16;
        if (!kind) break;
        if (kind!=5) continue;
        uint32_t entries=144+(key>>16),aux=144+(layout&65535);
        if (entries%4 || entries>bytes || count>512 || count>(bytes-entries)/24 || aux>bytes) return CORAL_DB_TABLE;
        for (unsigned j=0;j<count;j++) {
            uint32_t e=entries+24*j,first=reg(mapping,e);
            for (unsigned k=0;k<3;k++) {
                if (first!=name[k] || reg(mapping,e+4)) continue;
                uint32_t addr=reg(mapping,e+16),data=reg(mapping,e+20),at=aux+(data>>16);
                if (got[k].address || (addr>>16)!=5 || (addr&3) || (data&65535)!=8 || at%4 || at>bytes-8)
                    return CORAL_DB_ENTRY;
                got[k]=(struct coral_ram_unit){addr,reg(mapping,at),(uint16_t)reg(mapping,at+4)};
            }
        }
    }
    if (!got[0].address || !got[1].address || !got[2].address) return CORAL_DB_NOT_FOUND;
    if (got[0].unit!=2050000 || got[0].width!=16 || got[1].unit!=3910000 || got[1].width!=64) return CORAL_DB_ENTRY;
    *out=(struct coral_ram_port){got[0],got[1],got[2].address};
    return CORAL_DB_OK;
}

// ---- traffic meter -------------------------------------------------------
// The memory controller's own counter (qcom,bimc-bwmon5), 64 KiB units. It
// keeps the busiest 4 ms window of each of four zones. No interrupt is used.
#define CORAL_RAM_METER 0x090cd000u
enum { METER_IRQ_CLEAR=0x08, METER_IRQ=0x0c, METER_ON=0x10, METER_CLEAR=0x14, METER_MASK=0x18, METER_MATCH=0x1c,
       METER_WINDOW=0x20, METER_HIGH=0x24, METER_MIDDLE=0x28, METER_LOW=0x2c, METER_ACTIONS=0x30,
       METER_COUNTS=0x34, METER_ZONE=0x44 };

static inline uint32_t coral_ram_units(unsigned mib) { return (mib*CORAL_RAM_WINDOW_MS*16+999)/1000; }
static inline unsigned coral_ram_mib(uint32_t units) { return units*1000/(CORAL_RAM_WINDOW_MS*16); }

struct coral_ram_meter {
    uint32_t (*read)(unsigned off);
    void (*write)(unsigned off,uint32_t value);     // In order, complete before the next one
};
static inline void coral_ram_meter_clear(const struct coral_ram_meter *m)
{
    m->write(METER_CLEAR,1);
    m->write(METER_CLEAR,0);        // Does not clear itself on every part
    m->write(METER_IRQ_CLEAR,15);
}
static inline bool coral_ram_meter_start(const struct coral_ram_meter *m)
{
    const uint32_t setup[][2]={
        {METER_IRQ,0},{METER_ON,0},{METER_MASK,0},{METER_MATCH,0},{METER_WINDOW,CORAL_RAM_WINDOW_MS*19200},
        {METER_HIGH,coral_ram_units(6881)},{METER_MIDDLE,coral_ram_units(2597)},{METER_LOW,coral_ram_units(500)},
        {METER_ACTIONS,0x95250901},{METER_COUNTS,UINT32_MAX},
    };
    for (unsigned i=0;i<sizeof(setup)/sizeof(*setup);i++) m->write(setup[i][0],setup[i][1]);
    if (m->read(METER_WINDOW)!=CORAL_RAM_WINDOW_MS*19200) return false;
    coral_ram_meter_clear(m);
    m->write(METER_ON,1);
    return true;
}
// The busiest window since the last call. False if the answer cannot be one.
static inline bool coral_ram_meter_read(const struct coral_ram_meter *m,unsigned *mib)
{
    uint32_t most=0;
    m->write(METER_ON,0);
    for (unsigned z=0;z<4;z++) {
        uint32_t v=m->read(METER_ZONE+4*z);
        if (v==UINT32_MAX) return false;
        if (v>most) most=v;
    }
    coral_ram_meter_clear(m);
    m->write(METER_ON,1);
    if (most>65535) return false;
    *mib=coral_ram_mib(most ? most+1 : 0);
    return *mib<=40000;
}
