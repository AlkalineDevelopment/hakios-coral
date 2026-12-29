// SPDX-License-Identifier: MIT
// Direct Pixel UFS terminal report. Inputs are bounded snapshots. The
// renderer never looks up a task, polls hardware or acquires a lock.
#pragma once
#include "coral_return.h"
#include "coral_exit_record.h"
#include "coral_display.h"
#include "coral_ufs_view.h"
#include "coral_cache_probe.h"

struct coral_end_view {
    struct coral_ufs_view u;
    struct coral_cache_sample cache;
    unsigned services,swaps,wrappers,failures,plugins;
    unsigned display[CORAL_DISPLAY_WORDS];
    unsigned other[CORAL_EXIT_SERVICES];
    uint64_t sb_first,sb_last,tm_first,tm_last,dm_last,pl_failed;
    uint64_t vote[3],missing,products0,longest,memory,range,pl_kill,tm_delivery;
    char site[CORAL_SITE_LENGTH],pid[16],name[17],ret[32],hint[20];
    const char *reason;
    bool timer,trace;
};

// Use the same bounded text range as the return classifier. Never put the
// log or live addresses on the panel. A task names the reporter, which
// may be different from the service named by the panic.
static inline void coral_end_detail(struct coral_end_view *v,const char *log,
                                    const struct coral_return_info *info,
                                    uintptr_t base,uintptr_t end,uintptr_t panic_caller)
{
    if (!info) return;
    char index[16];
    bool known=coral_panic_index(base,end,info->caller,index);
    snprintf(v->ret,sizeof(v->ret),"RET %s %c %uK/%uK",known ? index+5 : "NA",
        info->panic ? 'P' : 'R',(unsigned)((info->text+1023)/1024),
        (unsigned)((info->used+1023)/1024));
    if (v->timer || !coral_span_has(log,info->text,"panic(cpu ")) return;
    if (!coral_panic_site(log,info->text,v->site))
        coral_panic_index(base,end,panic_caller,v->site);
    if (coral_panic_task(log,info->text,v->pid,v->name) &&
        !strcmp(v->pid,"TASK PID 1") && !strcmp(v->name,"LAUNCHD") &&
        !strcmp(v->reason,"USERSPACE PANIC")) {
        unsigned hint=coral_launchd_hint(log,info->text);
        snprintf(v->hint,sizeof(v->hint),"U%u %04X",hint>>16,hint&0xffff);
    }
}

static void coral_end_line(volatile uint32_t *fb,unsigned y,unsigned size,
                           uint32_t ink,const char *text)
{
    coral_cell(fb,SIDE,y,CORAL_TEXT_WIDTH,size,false,ink,text);
}

// Same alignment across sections. Keep headings and the reason within
// the camera preview even when the top of the physical panel is cropped.
static void coral_section(volatile uint32_t *fb,unsigned y,const char *title,const char *value)
{
    fill(fb,SIDE,y-28,CORAL_TEXT_WIDTH,4,0xff405365u);
    coral_cell(fb,SIDE,y,700,8,false,MINT,title);
    coral_cell(fb,SIDE+710,y,510,8,true,WHITE,value);
}

static void coral_end_event(volatile uint32_t *fb,unsigned y,const char *tag,
                            uint64_t event,const char *absent)
{
    char left[32],right[16];
    if (!event) {
        coral_end_line(fb,y,8,CORAL_SUBTLE,absent);
        return;
    }
    coral_exit_line(left,tag,event);
    unsigned stamp=(unsigned)(event>>42);
    if (stamp) snprintf(right,sizeof(right),"%uS",stamp-1);
    else memcpy(right,"--",3);
    unsigned split=CORAL_TEXT_WIDTH-((unsigned)strlen(right)*48+16);
    if (split<890) split=890;
    uint32_t ink=((event>>17)&511) ? AMBER : WHITE;
    coral_cell(fb,SIDE,y,split-8,8,false,ink,left);
    coral_cell(fb,SIDE+split,y,CORAL_TEXT_WIDTH-split,8,true,WHITE,right);
}

static void coral_end_cause(volatile uint32_t *fb,const struct coral_end_view *v)
{
    const struct coral_ufs_view *s=&v->u;
    char a[48],b[32];
    coral_setup_label(s->setup,b);
    snprintf(a,sizeof(a),"BOOT %05X J%u",s->seen,s->jobs);
    coral_pair(fb,56,692,7,a,b,CORAL_SUBTLE);
    coral_service_label(v->services,a);
    if (v->trace) {
        snprintf(b,sizeof(b),"PPS%u/%u",!!(s->seen&CORAL_POWERLOG_WRITTEN),
                 !!(s->seen&CORAL_POWERLOG_ATTEMPT));
        coral_pair(fb,126,942,7,a,b,s->seen&CORAL_POWERLOG_ATTEMPT ? AMBER : CORAL_SUBTLE);
    } else coral_end_line(fb,126,7,CORAL_SUBTLE,a);
    // Keep first logged signals for ancillary services. SB and TM each
    // have a separate timed history below.
    static const unsigned slots[]={0,2,3,4};
    unsigned filled=0;
    for (unsigned i=0;i<4;i++) {
        unsigned k=slots[i],word=v->other[k];
        if (!word) continue;
        snprintf(a,sizeof(a),"%s %u/%u/%u",coral_exit_tags[k],word>>13,(word>>8)&31,word&255);
        coral_cell(fb,SIDE+620*(filled%2),201+70*(filled/2),600,7,false,AMBER,a);
        ++filled;
    }
    if (!filled && v->range) {
        snprintf(a,sizeof(a),"RAM HI %uM",(unsigned)v->range);
        snprintf(b,sizeof(b),"AV LO %uM",(unsigned)(v->range>>32));
        coral_pair(fb,201,600,7,a,b,CORAL_SUBTLE);
    }
    if (filled<=2 && (v->memory || v->range)) {
        snprintf(a,sizeof(a),"RAMFS %uM",(unsigned)v->memory);
        snprintf(b,sizeof(b),"AVAIL %uM",(unsigned)(v->memory>>32));
        coral_pair(fb,271,600,7,a,b,WHITE);
    }

    uint32_t accent=v->timer ? MINT : AMBER;
    fill(fb,SIDE,356,CORAL_TEXT_WIDTH,7,accent);
    coral_end_line(fb,398,10,accent,v->reason);
    snprintf(a,sizeof(a),"%s%s%s",v->name,*v->name && *v->pid ? " " : "",
             *v->pid ? v->pid+5 : "TASK --");
    snprintf(b,sizeof(b),"%u S",s->seconds);
    coral_pair(fb,505,835,8,a,b,WHITE);
    coral_end_line(fb,587,8,WHITE,*v->site ? v->site : "SITE --");
    coral_end_line(fb,669,8,CORAL_SUBTLE,*v->ret ? v->ret : "RET --");
    const char *shutdown=coral_shutdown_label(s->seen);
    if (shutdown && strcmp(shutdown,v->reason))
        coral_pair(fb,751,890,7,shutdown,v->hint,AMBER);
    else if (*v->hint) coral_end_line(fb,751,8,AMBER,v->hint);
    else {
        if (s->vnode_target) snprintf(a,sizeof(a),"VN %u/%u",s->vnodes,s->vnode_target);
        else memcpy(a,"VN --",6);
        snprintf(b,sizeof(b),"PROC %u",s->processes);
        coral_pair(fb,751,765,8,a,b,CORAL_SUBTLE);
    }
}

static void coral_end_services(volatile uint32_t *fb,const struct coral_end_view *v)
{
    const struct coral_ufs_view *s=&v->u;
    const struct coral_service_health *h=&s->health;
    char a[56],b[40];
#ifdef CORAL_WD_TRIAL
    snprintf(b,sizeof(b),"%s",s->seen&CORAL_WD_OBSERVED ? "WD SEEN" :
             s->seen&CORAL_WD_VOLATILE ? "WD TRIAL" : "WD PENDING");
#else
    snprintf(b,sizeof(b),"%u BEATS",s->beats);
#endif
    coral_section(fb,884,"UI / WATCHDOG",b);
    snprintf(a,sizeof(a),"SB %u  BB %u",s->springboard,s->backboard);
    snprintf(b,sizeof(b),"F%u",v->swaps);
    coral_pair(fb,966,843,8,a,b,WHITE);
    coral_end_event(fb,1048,"SB",v->sb_first,"SB NO EXIT SEEN");
    if (v->sb_last!=v->sb_first) coral_end_event(fb,1130,"SB",v->sb_last,"");
    if (s->seen&CORAL_DISPLAY_CONFIGURED) {
        coral_display_line(a,v->display[0]);
        coral_end_line(fb,1212,8,(v->display[0]&0xff00) ? AMBER : WHITE,a);
        if (coral_display_hooks(v->display)) {
            char ui[32],poster[32];
            coral_ui_line(ui,v->display[1]);
            coral_poster_line(poster,v->display[2],v->display[3]);
            snprintf(a,sizeof(a),"%s %s",ui,poster);
            coral_end_line(fb,1273,5,((v->display[1]|v->display[2]|v->display[3])&0xff00) ? AMBER : WHITE,a);
        }
    } else coral_end_line(fb,1212,8,MUTED,"BL OFF");

    snprintf(b,sizeof(b),"DM %u",h->migrator);
    coral_section(fb,1340,"MIGRATION",b);
    if (v->trace) snprintf(a,sizeof(a),"DM X%u PL%u X%u BAD%u",h->dm_exits,
                           v->plugins,v->wrappers,v->failures);
    else snprintf(a,sizeof(a),"DM X%u PL TRACE OFF",h->dm_exits);
    coral_end_line(fb,1422,8,v->failures ? AMBER : WHITE,a);
    coral_end_event(fb,1504,"DM",v->dm_last,"DM NO EXIT SEEN");
    if (v->trace) coral_end_event(fb,1586,"PL",v->pl_failed,
                                 v->failures ? "PL FAILURE NO PID" : "PL NO FAILURE SEEN");
    if (h->dm_kill || v->pl_kill) {
        coral_migration_label(a,h->dm_kill ? CORAL_DM : CORAL_PL,h->dm_kill ? h->dm_kill : v->pl_kill);
        coral_end_line(fb,1668,8,AMBER,a);
    } else if (v->longest) {
        coral_worker_line(a,v->longest);
        coral_end_line(fb,1668,8,WHITE,a);
    }

    snprintf(b,sizeof(b),"TM %u X%u",h->thermal,h->tm_exits);
    coral_section(fb,1796,"THERMAL",b);
    coral_end_event(fb,1878,"TM",v->tm_first,"TM NO EXIT SEEN");
    if (v->tm_last!=v->tm_first) coral_end_event(fb,1960,"TM",v->tm_last,"");
    unsigned recent=(unsigned)(v->tm_delivery>>8)&255,direct=(unsigned)v->tm_delivery&255;
    bool at_exit=v->tm_last && (v->tm_delivery>>32)==(v->tm_last&0x1ffff);
    if (v->missing) {
        coral_sensor_label(v->missing,a);
        coral_end_line(fb,2042,8,AMBER,a);
        if (at_exit) snprintf(a,sizeof(a),"%08X%08X X%u T%u",
                             (unsigned)(v->missing>>32),(unsigned)v->missing,recent,direct);
        else snprintf(a,sizeof(a),"MASK %08X%08X",(unsigned)(v->missing>>32),(unsigned)v->missing);
        coral_end_line(fb,2124,8,WHITE,a);
    } else {
        if (h->tm_exits) {
            const char *why=h->reason==CORAL_WHY_CHECKIN ? "TM MISSED CHECKIN" :
                h->reason==CORAL_WHY_OTHER ? "TM OTHER CONTEXT" : "TM NO DETAIL";
            coral_end_line(fb,2042,8,AMBER,why);
        }
        if (at_exit) snprintf(a,sizeof(a),"EXIT HID %u T%u",recent,direct);
        else snprintf(a,sizeof(a),"HID %u/26 T%u",h->recent,h->direct);
        if (at_exit) snprintf(b,sizeof(b),"NOW %u E%u",h->recent,h->errors);
        else if (h->age==UINT32_MAX) snprintf(b,sizeof(b),"-- E%u",h->errors);
        else snprintf(b,sizeof(b),"%uS E%u",h->age,h->errors);
        coral_pair(fb,2124,715,8,a,b,h->errors ? AMBER : WHITE);
    }
    // Both banks use the same published/open/copied bit order.
    snprintf(a,sizeof(a),"H %04X%04X%04X %04X%04X%04X",
             (unsigned)v->products0&65535,(unsigned)(v->products0>>16)&65535,
             (unsigned)(v->products0>>32)&65535,(unsigned)s->products&65535,
             (unsigned)(s->products>>16)&65535,(unsigned)(s->products>>32)&65535);
    coral_end_line(fb,2206,7,CORAL_SUBTLE,a);
}

static void coral_end_hardware(volatile uint32_t *fb,const struct coral_end_view *v)
{
    const struct coral_ufs_view *s=&v->u;
    unsigned count=coral_tsens_count(s->temperature),channel=s->peak_channel;
    char a[64],b[40],chip[16],peak[16],cell[16];
    snprintf(b,sizeof(b),"H%u F%u",s->heat,s->invalid);
    if (s->lmh.status==CORAL_LMH_READY)
        snprintf(b,sizeof(b),"IRQ%u/%u I%02X",s->lmh.events[0],s->lmh.events[1],s->lmh.thermal&255);
    else if (s->lmh.status)
        snprintf(b,sizeof(b),"LMH E%u RC%d",s->lmh.status,s->lmh.error);
    coral_section(fb,2324,"CLOCKS / TEMP",b);
    coral_celsius(chip,count,coral_tsens_now(s->temperature));
    coral_celsius(peak,count,coral_tsens_peak(s->temperature));
    unsigned code=(unsigned)(s->battery>>56);
    if (code) snprintf(cell,sizeof(cell),"E%u",code);
    else coral_celsius(cell,(s->battery>>40)&65535,(int)((s->battery&2047)^1024)-1024);
    snprintf(a,sizeof(a),"T%u %s %c%u %s B%s",count,chip,channel<16?'A':'B',channel%16,peak,cell);
    coral_end_line(fb,2406,8,code || count!=28 ? AMBER : WHITE,a);
    if (s->clock_mode==2 || s->clock_mode==3) {
        unsigned skin_error=(unsigned)(s->skin>>60),fcc_error=s->fcc>>24;
        if (s->skin) {
            unsigned t=(unsigned)s->skin&16383;
            if (skin_error) snprintf(b,sizeof(b),"SK E%u",skin_error);
            else snprintf(b,sizeof(b),"SK%u.%02u",t/100,t%100);
            snprintf(a,sizeof(a),"%u/%u/%u %s",s->mhz[0]&65535,s->mhz[1]&65535,
                     s->mhz[2]&65535,b);
        } else snprintf(a,sizeof(a),"MHZ %u %u %u",s->mhz[0]&65535,s->mhz[1]&65535,s->mhz[2]&65535);
        coral_end_line(fb,2488,8,skin_error ? AMBER : WHITE,a);
        char pct[3][6];
        for (unsigned i=0;i<3;++i) {
            unsigned n=(unsigned)v->vote[i],low=(unsigned)(v->vote[i]>>32);
            if (n && low<=n) snprintf(pct[i],sizeof(pct[i]),"%u%%",
                                      (unsigned)(((uint64_t)low*100+n/2)/n));
            else memcpy(pct[i],"--",3);
        }
        if (s->skin) {
            if (fcc_error) snprintf(b,sizeof(b),"FCC E%u",fcc_error);
            else if (skin_error) snprintf(b,sizeof(b),"FCC --");
            else snprintf(b,sizeof(b),"FCC%u",(s->fcc&255)*50);
            snprintf(a,sizeof(a),"%s LO %s %s %s",b,pct[0],pct[1],pct[2]);
        } else snprintf(a,sizeof(a),"BELOW MAX %s %s %s",pct[0],pct[1],pct[2]);
        coral_end_line(fb,2570,8,fcc_error ? AMBER : CORAL_SUBTLE,a);
    } else {
        snprintf(a,sizeof(a),"OSM MODE %u",s->clock_mode);
        coral_end_line(fb,2488,8,s->clock_mode>=10 ? AMBER : MUTED,a);
    }

    unsigned status=(unsigned)(s->storage>>32),t=(unsigned)s->io&0xfffff;
    snprintf(b,sizeof(b),"CODE %u",status);
    memcpy(a,"UFS / 64K",10);
    if (s->link) {
        memcpy(a,"UFS ",4);
        (void)coral_link_label(a+4,s->link);
    }
    coral_section(fb,2690,a,s->storage ? b : "--");
    snprintf(a,sizeof(a),"%u GROUPS",(unsigned)s->storage);
    snprintf(b,sizeof(b),"LOCK %u.%uS",t/10,t%10);
    coral_pair(fb,2772,640,8,a,b,status ? AMBER : WHITE);
    snprintf(a,sizeof(a),"POLL %u%%  SHA %u%%",(unsigned)(s->io>>20)&255,(unsigned)(s->io>>28)&255);
    snprintf(b,sizeof(b),"Q%u/%u",(unsigned)(s->batches>>32),s->sweep ? (unsigned)(s->sweep>>48) : 1);
    coral_pair(fb,2854,810,8,a,b,CORAL_SUBTLE);
    if (v->cache.lookups) {
        char hit[8],miss[8];
        coral_wait_label(hit,v->cache.p99[0]);
        coral_wait_label(miss,v->cache.p99[1]);
        snprintf(a,sizeof(a),"U%u R%u H%s M%s",v->cache.unique,v->cache.repeats,hit,miss);
        coral_end_line(fb,2936,8,WHITE,a);
    }
}

static void coral_draw_end_view(volatile uint32_t *fb,const struct coral_end_view *v)
{
    fill(fb,0,0,WIDTH,HEIGHT,DARK);
    coral_end_cause(fb,v);
    coral_end_services(fb,v);
    coral_end_hardware(fb,v);
}
