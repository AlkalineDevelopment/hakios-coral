// SPDX-License-Identifier: MIT
// Two small lines of frame timing in the place of the iPhone's notch, where
// iOS draws nothing. Only with CORAL_METER=1. One thread, the presenter.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { CORAL_METER_LINE=32, CORAL_METER_PAUSE_US=90000, CORAL_METER_US=1000000 };
struct coral_meter {
    uint64_t taken,drawing,last,since;          // Microseconds
    uint64_t gap,wait,draw;                     // Sums of this second
    unsigned frames,gaps,worst;
    unsigned fps,longest,wait_tenths,draw_tenths;   // Of the last second with movement
};
struct coral_meter_view { unsigned mhz,busy,l3; uint32_t ram; int skin; unsigned hz,panel; int ma; unsigned charge,usb; };

static inline void coral_meter_frame(struct coral_meter *m,uint64_t now)
{
    if (!m->since) m->since=now;
    if (m->last && now>m->last && now-m->last<CORAL_METER_PAUSE_US) {
        unsigned gap=(unsigned)(now-m->last);
        m->gap+=gap;
        m->gaps++;
        if (gap>m->worst) m->worst=gap;
    }
    m->last=now;
    if (m->taken && m->drawing>=m->taken && now>=m->drawing) {
        m->wait+=m->drawing-m->taken;
        m->draw+=now-m->drawing;
        m->frames++;
    }
    m->taken=m->drawing=0;
    if (now-m->since<CORAL_METER_US) return;
    // A still picture leaves the last answer standing.
    if (m->gaps>=5 && m->frames) {
        m->fps=(unsigned)((m->gaps*1000000ull+m->gap/2)/m->gap);
        m->longest=(m->worst+500)/1000;
        m->wait_tenths=(unsigned)(m->wait/m->frames+50)/100;
        m->draw_tenths=(unsigned)(m->draw/m->frames+50)/100;
    }
    m->since=now;
    m->gap=m->wait=m->draw=0;
    m->frames=m->gaps=m->worst=0;
}

// Frames a second and the longest gap in ms, then the average wait for the
// GPU and the copy to the panel in ms. Below, the GPU's clock and load, the
// RAM step and the traffic in MiB/s, the processors' shared cache in MHz where
// the governor has it, and the skin sensor.
static inline void coral_meter_text(char a[CORAL_METER_LINE],char b[CORAL_METER_LINE],
                                    const struct coral_meter *m,const struct coral_meter_view *v)
{
    static const uint16_t step[]={762,1144,1720,2086,2597,2929,3879,5161,5931,6881,7980};
    unsigned at=v->ram&4095,code=v->ram>>24;
    unsigned w=m->wait_tenths<999 ? m->wait_tenths : 999,d=m->draw_tenths<999 ? m->draw_tenths : 999;
    snprintf(a,CORAL_METER_LINE,"F%u MAX%u G%u.%u C%u.%u",m->fps<999 ? m->fps : 999,
        m->longest<999 ? m->longest : 999,w/10,w%10,d/10,d%10);
    char l3[8]="";
    if (v->l3) snprintf(l3,sizeof(l3)," L%u",v->l3%10000);
    if (code && code!=3) snprintf(b,CORAL_METER_LINE,"%u %u%% RAM E%u%s S%d",v->mhz,v->busy,code,l3,v->skin);
    else snprintf(b,CORAL_METER_LINE,"%u %u%% R%u T%u%s%s S%d",v->mhz,v->busy,at && at<=11 ? step[at-1] : 0,
        ((v->ram>>12)&4095)*16,code ? "?" : "",l3,v->skin);
}

// The panel's rate or the code that kept it as it was, the current into the
// battery, the charger's own state, and the USB device.
static inline void coral_meter_power(char c[CORAL_METER_LINE],const struct coral_meter_view *v)
{
    static const char *const state[]={"INHIBIT","TRICKLE","PRE","FAST","TAPER","FULL","PAUSE","OFF"};
    char hz[12];
    if (v->panel && v->panel!=255) snprintf(hz,sizeof(hz),"E%u",v->panel%100);
    else snprintf(hz,sizeof(hz),"%uHZ",v->hz%1000);
    snprintf(c,CORAL_METER_LINE,"%s %s%dMA %s U%u",hz,v->ma>0 ? "+" : "",v->ma%10000,
        !(v->charge&1) ? "?" : v->charge&2 ? state[v->charge>>8&7] : "NO CABLE",v->usb%100);
}
