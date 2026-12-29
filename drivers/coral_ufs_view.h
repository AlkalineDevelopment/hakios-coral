// SPDX-License-Identifier: MIT
// Physical DSU startup only. No bus access, locks or allocation while
// drawing. The panic summary and the compositor own separate displays.
#pragma once
#include "coral_service_health.h"
#include "coral_thermal_guard.h"

struct coral_ufs_view {
    uint64_t storage,io,sweep,batches,link,battery,temperature,products;
    unsigned seen,jobs,setup,seconds,beats,processes,springboard,backboard,mac;
    unsigned touch_hid,key_hid;
    unsigned clock_mode,mhz[3],peak_channel,heat,invalid;
    uint64_t skin;
    unsigned fcc;
    struct coral_lmh_report lmh;
    unsigned vnodes,vnode_target;
    bool arm_digest;
    const char *exit_text;
    struct coral_service_health health;
};

#define CORAL_TEXT_WIDTH (WIDTH-2*SIDE)
#define CORAL_SUBTLE 0xffa1b6cbu

// Text cells have a fixed footprint. Shrinking values and blank states
// must erase all pixels of the previous sample, including the last digit.
static void coral_cell(volatile uint32_t *fb,unsigned x,unsigned y,unsigned w,
                       unsigned size,bool right,uint32_t ink,const char *text)
{
    unsigned n=(unsigned)strlen(text);
    fill(fb,x,y,w,size*7,DARK);
    if (!n) return;
    if (n*6*size>w) size=w/(n*6);
    if (!size) return;
    if (right) x+=w-n*6*size+size;
    label(fb,x,y,size,ink,text);
}

static void coral_pair(volatile uint32_t *fb,unsigned y,unsigned split,unsigned size,
                       const char *left,const char *right,uint32_t ink)
{
    coral_cell(fb,SIDE,y,split-16,size,false,WHITE,left);
    coral_cell(fb,SIDE+split,y,CORAL_TEXT_WIDTH-split,size,true,ink,right);
}

static void coral_rule(volatile uint32_t *fb,unsigned y)
{
    fill(fb,SIDE,y,CORAL_TEXT_WIDTH,4,MUTED);
}

static void coral_column(volatile uint32_t *fb,unsigned col,unsigned y,unsigned size,
                         uint32_t ink,const char *text)
{
    // Three right-aligned columns after a 380-pixel label.
    coral_cell(fb,SIDE+380+280*col,y,280,size,true,ink,text);
}

static void coral_service_rows(volatile uint32_t *fb,const struct coral_ufs_view *s)
{
    const struct coral_service_health *h=&s->health;
    char a[40],b[40],pid[12];
    fill(fb,SIDE,52,CORAL_TEXT_WIDTH,49,DARK);
    if (h->thermal || h->tm_exits) {
        snprintf(a,sizeof(a),"HID %u/26 T%u",h->recent,h->direct);
        if (h->age==UINT32_MAX) snprintf(b,sizeof(b),"AGE -- E%u",h->errors);
        else snprintf(b,sizeof(b),"AGE %uS E%u",h->age,h->errors);
        coral_pair(fb,52,650,7,a,b,h->errors ? AMBER : CORAL_SUBTLE);
    } else {
        coral_temp_label(a,s->products);
        a[1]='Y';
        coral_pair(fb,52,735,6,a,(s->seen&CORAL_CURRENT_DATA) ? "VAR 24B156" : "",CORAL_SUBTLE);
    }
    snprintf(pid,sizeof(pid),"%u",h->thermal);
    snprintf(a,sizeof(a),"TM %s X%u",h->thermal ? pid : "--",h->tm_exits);
    snprintf(pid,sizeof(pid),"%u",h->migrator);
    if (h->dm_exits)
        snprintf(b,sizeof(b),"DM %s X%u %c%u",h->migrator ? pid : "--",h->dm_exits,
                 h->dm_status&256 ? 'S' : 'R',h->dm_status&255);
    else snprintf(b,sizeof(b),"DM %s X0",h->migrator ? pid : "--");
    coral_pair(fb,125,550,7,a,b,h->dm_status ? AMBER : CORAL_SUBTLE);
    if (s->vnode_target) {
        snprintf(a,sizeof(a),"VN %u/%u",s->vnodes,s->vnode_target);
        coral_cell(fb,SIDE,210,624,7,false,CORAL_SUBTLE,a);
    }
    if (h->tm_exits) {
        if (h->reason==CORAL_WHY_MISSING) coral_sensor_label(h->missing,a);
        else snprintf(a,sizeof(a),"TM %s",h->reason==CORAL_WHY_CHECKIN ? "MISSED CHECKIN" :
                      h->reason==CORAL_WHY_OTHER ? "OTHER CONTEXT" : "NO DETAIL");
        coral_cell(fb,SIDE,300,CORAL_TEXT_WIDTH,7,false,AMBER,a);
    } else if (h->dm_kill) {
        coral_migration_label(a,CORAL_DM,h->dm_kill);
        coral_cell(fb,SIDE,300,CORAL_TEXT_WIDTH,7,false,AMBER,a);
    }
}

static void coral_boot_checks(volatile uint32_t *fb,const struct coral_ufs_view *s)
{
    char a[32],b[32];
    coral_service_rows(fb,s);
    const char *shutdown=coral_shutdown_label(s->seen);
    const char *warning=shutdown ? shutdown : s->exit_text;
    snprintf(b,sizeof(b),"%u S",s->seconds);
    const char *title="XNU UFS LOG";
    if (s->mac) {
        snprintf(a,sizeof(a),"UFS MAC X%X",s->mac&15);
        title=s->mac==31 ? "UFS MAC OK" : a;
    }
    if (s->seen&CORAL_DATA_NEW) title="DATA RW NEW";
    if (s->seen&CORAL_DATA_REUSED) title="DATA REOPEN";
    coral_cell(fb,SIDE,400,780,11,false,s->mac && s->mac!=31 ? AMBER : MINT,title);
    coral_cell(fb,SIDE+790,408,430,9,true,WHITE,b);
    coral_rule(fb,514);

    static const char *const keys[]={"OS FILES","LAUNCHD","CACHE SENT","EARLY BOOT"};
    for (unsigned i=0;i<4;++i) {
        bool ok=(s->seen&(1u<<i))!=0;
        coral_pair(fb,547+i*78,820,9,keys[i],ok ? (i ? "SEEN" : "15/15") : "--",ok ? MINT : MUTED);
    }
    snprintf(b,sizeof(b),"%u",s->jobs);
    coral_pair(fb,859,820,9,"JOBS CHECK",s->jobs==8 ? "PASS" : b,
               s->jobs==8 ? MINT : s->jobs>1 ? AMBER : CORAL_SUBTLE);
    coral_setup_label(s->setup,b);
    // The warning shares both cells and is one font size taller.
    fill(fb,SIDE,949,CORAL_TEXT_WIDTH,56,DARK);
    if (warning && *warning) coral_cell(fb,SIDE,949,CORAL_TEXT_WIDTH,8,false,AMBER,warning);
    else {
        const char *prefs=(s->seen&CORAL_SETUP_PREFS) ? "APPS 50 PREFS SET" : "APPS 50";
        if (s->seen&CORAL_HOST_UUID)
            prefs=(s->seen&CORAL_SETUP_PREFS) ? "A50 PREFS UUID OK" : "APPS 50 UUID OK";
        if (s->seen&CORAL_HOST_MISSING)
            prefs=(s->seen&CORAL_SETUP_PREFS) ? "A50 PREFS UUID --" : "APPS 50 UUID --";
        if (s->seen&CORAL_MIGRATION_SEEDED)
            prefs=(s->seen&CORAL_HOST_UUID) ? "A50 SEED UUID OK" : "A50 SEED UUID --";
        if (s->backboard && (s->touch_hid || s->key_hid)) {
            unsigned k=s->key_hid,t=s->touch_hid;
            snprintf(a,sizeof(a),"T%s%02X K%s%02X U%X P%X",
                t&(1u<<24) ? "+" : "-",t&255,k&(1u<<24) ? "+" : "-",k&255,
                (k>>8)&7,(k>>20)&7);
            coral_cell(fb,SIDE,949,730,7,false,((t&k)&(1u<<24)) ? MINT : AMBER,a);
        } else coral_cell(fb,SIDE,949,730,7,false,CORAL_SUBTLE,(s->seen&CORAL_APPS) ? prefs : "");
        coral_cell(fb,SIDE+740,949,480,7,true,CORAL_SUBTLE,b);
    }
    coral_rule(fb,1028);

    const unsigned pids[]={s->springboard,s->backboard};
    for (unsigned i=0;i<2;++i) {
        snprintf(b,sizeof(b),"PID %u",pids[i]);
        coral_pair(fb,1061+86*i,660,9,i ? "BACKBOARDD" : "SPRINGBOARD",
                   pids[i] ? b : "--",pids[i] ? MINT : MUTED);
    }
    snprintf(a,sizeof(a),"PROCESSES %u",s->processes);
#ifdef CORAL_WD_TRIAL
    snprintf(b,sizeof(b),"%s",s->seen&CORAL_WD_OBSERVED ? "WD SEEN" :
             s->seen&CORAL_WD_VOLATILE ? "WD TRIAL" : "WD PENDING");
#else
    snprintf(b,sizeof(b),"WD BEATS %u",s->beats);
#endif
    coral_pair(fb,1236,650,8,a,b,s->beats ? MINT : CORAL_SUBTLE);
    unsigned dm=coral_setup_state(s->setup,1);
    coral_pair(fb,1314,720,8,"DATA MIGRATOR",dm==2 ? "ACTIVE" : dm ? "SEEN" : "--",
               dm==2 ? MINT : CORAL_SUBTLE);
}

static void coral_clock_rows(volatile uint32_t *fb,const struct coral_ufs_view *s)
{
    static const char *const groups[]={"SMALL","BIG","PRIME"};
    coral_rule(fb,1401);
    label(fb,SIDE,1438,8,MINT,"CPU MHZ");
    label(fb,SIDE,1520,9,WHITE,"REQUEST");
    label(fb,SIDE,1610,9,WHITE,"PEAK");
    for (unsigned i=0;i<3;++i) {
        coral_column(fb,i,1442,7,CORAL_SUBTLE,groups[i]);
        for (unsigned j=0;j<2;++j) {
            unsigned value=(s->mhz[i]>>(16*j))&65535;
            char num[12];
            snprintf(num,sizeof(num),"%u",value);
            coral_column(fb,i,1514+90*j,10,j ? WHITE : MINT,value ? num : "--");
        }
    }
}

static void coral_celsius(char out[16],bool valid,int tenths)
{
    if (!valid) {
        memcpy(out,"--",3);
        return;
    }
    unsigned n=(unsigned)(tenths<0 ? -tenths : tenths);
    snprintf(out,16,"%s%u.%uC",tenths<0 ? "-" : "",n/10,n%10);
}

static void coral_thermal_rows(volatile uint32_t *fb,const struct coral_ufs_view *s)
{
    unsigned count=coral_tsens_count(s->temperature);
    int now=coral_tsens_now(s->temperature), peak=coral_tsens_peak(s->temperature);
    unsigned code=(unsigned)(s->battery>>56), samples=(unsigned)(s->battery>>40)&65535;
    int cell=(int)((s->battery&2047)^1024)-1024;
    char a[40],b[36],t[16];
    coral_rule(fb,1713);
    snprintf(a,sizeof(a),"MAX %c%u",s->peak_channel<16 ? 'A' : 'B',s->peak_channel%16);
    const unsigned x[]={SIDE,SIDE+420,SIDE+840};
    const char *const keys[]={"CHIP NOW",count ? a : "CHIP MAX","BATTERY"};
    const int values[]={now,peak,cell};
    for (unsigned i=0;i<3;++i) {
        bool valid=i==2 ? samples && !code : count!=0;
        bool warm=i==2 ? cell>=420 : values[i]>=CORAL_LMH_HIGH/100;
        coral_cell(fb,x[i],1749,380,7,false,CORAL_SUBTLE,keys[i]);
        coral_celsius(t,valid,values[i]);
        coral_cell(fb,x[i],1819,380,10,false,!valid ? MUTED : warm ? AMBER : WHITE,t);
    }
    if (s->lmh.status==CORAL_LMH_READY)
        snprintf(a,sizeof(a),"T%u/28 LMH OK",count);
    else if (s->lmh.status)
        snprintf(a,sizeof(a),"LMH E%u",s->lmh.status);
    else snprintf(a,sizeof(a),"SENSORS %u/28",count);
    if (code) snprintf(b,sizeof(b),"ERR %u D%u N%u",code,(unsigned)(s->battery>>24)&65535,samples);
    else if (samples) snprintf(b,sizeof(b),"%u MV  N%u",(unsigned)(s->battery>>11)&8191,samples);
    else memcpy(b,"--",3);
    if (s->lmh.status>CORAL_LMH_READY) snprintf(b,sizeof(b),"RC %d",s->lmh.error);
    else if (s->lmh.status && (s->seconds/4)%2)
        snprintf(b,sizeof(b),"IRQ %u/%u I%02X",s->lmh.events[0],s->lmh.events[1],s->lmh.thermal&255);
    coral_pair(fb,1940,575,7,a,b,code || s->lmh.status>CORAL_LMH_READY ||
               s->lmh.thermal ? AMBER : WHITE);
    if (s->skin && !(s->skin>>60)) {
        unsigned raw=(unsigned)s->skin&16383;
        snprintf(a,sizeof(a),"SKIN %u.%02uC",raw/100,raw%100);
        if (s->fcc>>24) snprintf(b,sizeof(b),"FCC ERR %u",s->fcc>>24);
        else snprintf(b,sizeof(b),"FCC %u MA",(s->fcc&255)*50);
    } else if (s->skin>>60) {
        snprintf(a,sizeof(a),"SKIN ERR %u",(unsigned)(s->skin>>60));
        snprintf(b,sizeof(b),"INPUT CUTS %u",s->invalid);
    } else if (s->clock_mode==2 || s->clock_mode==3) {
        snprintf(a,sizeof(a),"HEAT CUTS %u",s->heat);
        snprintf(b,sizeof(b),"INPUT CUTS %u",s->invalid);
    } else {
        snprintf(a,sizeof(a),"CLOCK CONTROL");
        if (s->clock_mode>=10) snprintf(b,sizeof(b),"TABLE ERR %u",s->clock_mode-10);
        else snprintf(b,sizeof(b),"OFF");
    }
    coral_pair(fb,2015,610,7,a,b,s->invalid || s->clock_mode>=10 ||
        (s->skin>>60) || (s->fcc>>24) ? AMBER : CORAL_SUBTLE);
}

// Active lanes and the slower gear, for example L1-2 G3B after a change.
// One digit per field. Unequal directions show the smaller count. Without
// a readout the high word is the link_note that explains why.
static bool coral_link_label(char out[16],uint64_t link)
{
    unsigned now=(unsigned)link,was=(unsigned)(link>>32);
    if (!now) {
        if (was) snprintf(out,16,"LINK N%u",was);
        return false;
    }
    unsigned a=now&7,b=(now>>3)&7,c=was&7,d=(was>>3)&7,g=(now>>18)&7,h=(now>>21)&7;
    unsigned lanes=a<b ? a : b,prior=c<d ? c : d,gear=g<h ? g : h;
    char series="-AB-"[(now>>24)&3];
    if (was && prior!=lanes) snprintf(out,16,"L%u-%u G%u%c",prior,lanes,gear,series);
    else snprintf(out,16,"L%u G%u%c",lanes,gear,series);
    return lanes==2;
}

static void coral_disk_rows(volatile uint32_t *fb,const struct coral_ufs_view *s)
{
    char a[40],b[40];
    uint64_t q=s->sweep, io=s->io;
    unsigned status=(unsigned)(s->storage>>32), tenths=(unsigned)io&0xfffff;
    coral_rule(fb,2105);
    snprintf(b,sizeof(b),"CODE %u",status);
    coral_cell(fb,SIDE,2140,660,9,false,MINT,"UFS READS");
    coral_cell(fb,SIDE+665,2140,555,9,true,status ? AMBER : s->storage ? MINT : MUTED,
               s->storage ? b : "--");
    snprintf(a,sizeof(a),"%u X 64K",(unsigned)s->storage);
    snprintf(b,sizeof(b),"EXTRA %u",(unsigned)s->batches);
    coral_pair(fb,2230,615,8,a,b,WHITE);
    snprintf(a,sizeof(a),"DEPTH %u",q ? (unsigned)(q>>48) : 1);
    snprintf(b,sizeof(b),"MAX BATCH %u",(unsigned)(s->batches>>32));
    coral_pair(fb,2318,570,8,a,b,WHITE);
    memcpy(a,"TEST",5);
    bool wide=coral_link_label(a,s->link);
    coral_cell(fb,SIDE,2426,380,7,false,!s->link ? CORAL_SUBTLE : wide ? MINT : AMBER,a);
    label(fb,SIDE,2502,8,WHITE,"US/64K");
    static const char *const depths[]={"Q1","Q4","Q31"};
    for (unsigned i=0;i<3;++i) {
        coral_column(fb,i,2426,7,CORAL_SUBTLE,depths[i]);
        snprintf(b,sizeof(b),"%u",(unsigned)(q>>(16*i))&65535);
        coral_column(fb,i,2498,9,WHITE,q ? b : "--");
    }
    coral_rule(fb,2600);
    snprintf(a,sizeof(a),"IO TIME %u.%u S",tenths/10,tenths%10);
    snprintf(b,sizeof(b),"CALLERS %u",(unsigned)(io>>44));
    coral_pair(fb,2650,720,8,a,b,WHITE);
    snprintf(a,sizeof(a),"WAIT %u%%",(unsigned)(io>>20)&255);
    snprintf(b,sizeof(b),"%s %u%%",s->arm_digest ? "SHA ARM" : "HASH",(unsigned)(io>>28)&255);
    coral_pair(fb,2745,610,8,a,b,WHITE);
    snprintf(b,sizeof(b),"%u%%",(unsigned)(io>>36)&255);
    coral_pair(fb,2840,925,8,"READ OVERLAP",b,WHITE);
}

static void coral_draw_ufs_view(volatile uint32_t *fb,const struct coral_ufs_view *s)
{
    coral_boot_checks(fb,s);
    coral_clock_rows(fb,s);
    coral_thermal_rows(fb,s);
    coral_disk_rows(fb,s);
}
