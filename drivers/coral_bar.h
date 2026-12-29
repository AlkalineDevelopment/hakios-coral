// SPDX-License-Identifier: MIT
// Optional direct-panel measurements on the 24B156 startup bar only.
// Include after the existing freestanding glyphs. Do not pass an IOSurface.
#pragma once
#include "coral_migration.h"
#include "coral_display.h"
#include "coral_exit_record.h"
#include "coral_cache_probe.h"
#include "coral_tsens.h"
#include "coral_lmh.h"

struct coral_bar_sample {
    unsigned seconds,beats,swaps,sb,bb,tm,dm,dm_exits,dm_status;
    unsigned helpers,plugins,exits,failures;
    uint64_t disk,io,dm_kill,pl_kill,worker;
    struct coral_cache_sample cache;
    uint64_t memory;
    const char *bundle;
    uint64_t skin,die,cell;
    struct coral_lmh_report lmh;
    unsigned die_recovered,die_missing,limit_low_mhz[2];
    unsigned peak_channel,input_cuts;
    unsigned fcc,wait_sb,wait_tm,wait_pl,wait_dm,mount_ms,writer_ms;
    bool display_enabled;
    unsigned display,seen;
};

enum { CORAL_BAR_ROWS=14 };
struct coral_bar_text {
    char row[CORAL_BAR_ROWS][32]; // Keep room to detect overflow at 25 characters.
    bool alert,worker,extended,sensor_error;
};

static inline bool coral_plugin_task(const char *name)
{
    return coral_migration_role(name)==CORAL_PL;
}

static inline void coral_bar_cache(struct coral_bar_text *out,const struct coral_bar_sample *s)
{
    const struct coral_cache_sample *c=&s->cache;
    const unsigned *f=c->fills;
    unsigned size=sizeof(out->row[0]);
    // N is the denominator for every shadow cache. D is a replay of the
    // same demand order through a cold, direct-mapped 4 MiB control.
    snprintf(out->row[7],size,"N%u D%u U%u",c->lookups,c->direct,c->unique);
    snprintf(out->row[8],size,"8W4 %u %u %u",f[0],f[1],f[2]);
    snprintf(out->row[9],size,"8W64 %u %u %u",f[3],f[4],f[5]);
    snprintf(out->row[10],size,"512 %u 1G %u",f[6],f[7]);
    unsigned t=(unsigned)(c->clear_ticks/1920000);
    snprintf(out->row[11],size,"R%u W%u/%u C%u.%uS",c->repeats,c->used,c->hinted,t/10,t%10);
    char h[8],hh[8],m[8],mm[8];
    coral_wait_label(h,c->p95[0]); coral_wait_label(hh,c->p99[0]);
    coral_wait_label(m,c->p95[1]); coral_wait_label(mm,c->p99[1]);
    snprintf(out->row[12],size,"H%s/%s M%s/%s US",h,hh,m,mm);
    snprintf(out->row[13],size,"RAM%u A%u RD%uM",(unsigned)s->memory,
             (unsigned)(s->memory>>32),(unsigned)(c->bytes>>20));
    if (c->capacity) {
        unsigned t=(unsigned)s->skin&16383;
        snprintf(out->row[7],size,"SK%u.%02u FCC%u C%uM",t/100,t%100,(s->fcc&255)*50,c->capacity);
        if (!s->skin) snprintf(out->row[7],size,"SK -- FCC -- C%uM",c->capacity);
        if ((s->skin>>60) || (s->fcc>>24))
            snprintf(out->row[7],size,"SK ERR%u FCC ERR%u",(unsigned)(s->skin>>60),s->fcc>>24);
        snprintf(out->row[8],size,"BND %s",s->bundle ? s->bundle : "NO OPEN SEEN");
        snprintf(out->row[9],size,"WAIT S%u T%u D%u P%u",
                 s->wait_sb,s->wait_tm,s->wait_dm,s->wait_pl);
        unsigned n=coral_tsens_count(s->die),cell=s->cell&2047,channel=s->peak_channel;
        int now=coral_tsens_now(s->die),peak=coral_tsens_peak(s->die);
        out->sensor_error=(s->skin>>60) || (s->fcc>>24) || (s->cell>>56) || n!=28 ||
                          !s->skin || !s->cell || now<0 || peak<0;
        if (!s->cell || (s->cell>>56))
            snprintf(out->row[10],size,"L%u/%u V%u BAT E%u",s->mount_ms,s->writer_ms,n,
                     (unsigned)(s->cell>>56));
        else
            snprintf(out->row[10],size,"L%u/%u V%u B%u.%u",s->mount_ms,s->writer_ms,
                     n,cell/10,cell%10);
        if (n && now>=0 && peak>=0)
            snprintf(out->row[11],size,"DIE%d.%d M%d.%d %c%u F%u",now/10,now%10,
                     peak/10,peak%10,channel<16?'A':'B',channel%16,s->input_cuts);
        else snprintf(out->row[11],size,"DIE UNAVAILABLE F%u",s->input_cuts);
        // Keep temperatures visible. Share the storage detail row with
        // the hardware constraint registers, IRQ counts and isolation mask.
        unsigned slot=(s->seconds/10)%(s->lmh.status ? 5 : 2);
        if (!slot)
            snprintf(out->row[12],size,"D%u G%u R%u",c->direct,f[7],c->repeats);
        if (slot==2)
            snprintf(out->row[12],size,"LMH %u/%u ISO%02X",s->lmh.rate&65535,
                     s->lmh.rate>>16,s->lmh.thermal&255);
        if (slot==3)
            snprintf(out->row[12],size,"IRQ %u/%u HI%u SV%02X",s->lmh.events[0],
                     s->lmh.events[1],(s->lmh.thermal>>16)&3,(s->lmh.thermal>>8)&255);
        if (slot==4)
            snprintf(out->row[12],size,"T%u/%u L%u/%u",
                     s->die_recovered>999999 ? 999999 : s->die_recovered,
                     s->die_missing>999999 ? 999999 : s->die_missing,
                     s->limit_low_mhz[0],s->limit_low_mhz[1]);
        if (s->lmh.status>CORAL_LMH_READY) {
            out->sensor_error=true;
            snprintf(out->row[12],size,"LMH E%u RC%d",s->lmh.status,s->lmh.error);
        }
    }
}

// Format on the existing two-second sampler, outside the swap path.
static inline void coral_bar_format(struct coral_bar_text *out,const struct coral_bar_sample *s)
{
    unsigned io=(unsigned)s->io&0xfffff,code=(unsigned)(s->disk>>32);
    out->sensor_error=false;
    unsigned size=sizeof(out->row[0]);
    snprintf(out->row[0],size,"XNU %uS WD%u F%u",s->seconds,s->beats,s->swaps);
    snprintf(out->row[1],size,"SB%u BB%u TM%u",s->sb,s->bb,s->tm);
    if (s->dm_exits)
        snprintf(out->row[2],size,"DM %u X%u %c%u H%u",s->dm,s->dm_exits,
                 s->dm_status&256 ? 'S':'R',s->dm_status&255,s->helpers);
    else snprintf(out->row[2],size,"DM %u X0 H%u",s->dm,s->helpers);
    snprintf(out->row[3],size,"PL %u X%u BAD %u",s->plugins,s->exits,s->failures);
    snprintf(out->row[4],size,"UFS %u E%u %u.%uS",(unsigned)s->disk,code,io/10,io%10);
    out->alert=code || s->failures || (s->dm_exits && s->dm_status);
    coral_migration_label(out->row[5],CORAL_DM,s->dm_kill);
    coral_migration_label(out->row[6],CORAL_PL,s->pl_kill);
    out->worker=!out->row[6][0] && (s->worker>>43);
    if (out->worker) {
        char worker[40];
        coral_worker_line(worker,s->worker);
        snprintf(out->row[6],size,"%s",worker);
    }
    // Migration failures have priority over the optional display counters.
    if (s->display_enabled && !out->row[5][0]) coral_display_line(out->row[5],s->display);
    out->extended=s->cache.lookups!=0;
    if (out->extended) {
        coral_bar_cache(out,s);
        snprintf(out->row[3],size,"PL %u X%u BAD %u PPS%u/%u",s->plugins,s->exits,s->failures,
                 !!(s->seen&CORAL_POWERLOG_WRITTEN),!!(s->seen&CORAL_POWERLOG_ATTEMPT));
    }
    for (unsigned i=0;i<(out->extended ? CORAL_BAR_ROWS : 7);++i) if (strlen(out->row[i])>25) {
        memcpy(out->row[i],"COUNT OVERFLOW",sizeof("COUNT OVERFLOW"));
        if (i==6) out->worker=false;
        out->alert=true;
    }
}

// This profile has a fixed 1440 x 3040 unflipped panel. Sample the strip
// and its margins on the finished copy. The bar advances through neutral
// gray, including its partly filled edges. Black screens are not a match.
static inline bool coral_bar_visible(const volatile uint32_t *fb)
{
    _Static_assert(WIDTH==1440 && HEIGHT==3040,"fixed Pixel bar geometry");
    for (unsigned x=292;x<=1148;x+=107) {
        uint32_t px=fb[1575*WIDTH+x]&0xffffff;
        if ((px&255)<48 || (px&255)*0x10101u!=px) return false;
        if ((fb[1560*WIDTH+x]|fb[1589*WIDTH+x])&0xffffff) return false;
    }
    if ((fb[1575*WIDTH+264]|fb[1575*WIDTH+1176])&0xffffff) return false;
    // Reject a different scene and avoid painting onto a retained label.
    for (unsigned y=200;y<3000;y+=160)
        for (unsigned x=120;x<1340;x+=120)
            if (fb[y*WIDTH+x]&0xffffff) return false;
    return true;
}

// A single presenter calls this before releasing the existing panel guard.
// Retire permanently on the first different frame. Only draw glyph pixels
// above the bar. The sampler never writes to the screen after handoff.
static inline bool coral_bar_draw(volatile uint32_t *fb,const struct coral_bar_text *text)
{
    if (!coral_bar_visible(fb)) return false;
    _Static_assert(376+(CORAL_BAR_ROWS-1)*80+24+56<1560,"trace above the bar");
    for (unsigned i=0;i<(text->extended ? CORAL_BAR_ROWS : 7);i++) if (text->row[i][0]) {
        bool trace=(i==5 && text->row[i][0]=='B') || (i==6 && text->worker);
        bool warning=i<7 && !trace && (i>=5 || (text->alert && i>=2));
        unsigned y=text->extended ? 376+i*80+(i>=7 ? 24 : 0) : 650+i*90;
        if (text->sensor_error && (i==7 || i==10 || i==11)) warning=true;
        label(fb,SIDE,y,8,warning ? AMBER : (i==0 || i==7) ? MINT : WHITE,text->row[i]);
    }
    return true;
}
