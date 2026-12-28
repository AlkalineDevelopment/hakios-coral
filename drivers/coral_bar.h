// SPDX-License-Identifier: MIT
// Optional direct-panel measurements on the 24B156 startup bar only.
// Include after the existing freestanding glyphs. Do not pass an IOSurface.
#pragma once
#include "coral_migration.h"
#include "coral_display.h"
#include "coral_exit_record.h"

struct coral_bar_sample {
    unsigned seconds,beats,swaps,sb,bb,tm,dm,dm_exits,dm_status;
    unsigned helpers,plugins,exits,failures;
    uint64_t disk,io,dm_kill,pl_kill,worker;
    bool display_enabled;
    unsigned display;
};

struct coral_bar_text {
    char row[7][32]; // Keep room to detect overflow at 25 characters.
    bool alert,worker;
};

static inline bool coral_plugin_task(const char *name)
{
    return coral_migration_role(name)==CORAL_PL;
}

// Format on the existing two-second sampler, outside the swap path.
static inline void coral_bar_format(struct coral_bar_text *out,const struct coral_bar_sample *s)
{
    unsigned io=(unsigned)s->io&0xfffff,code=(unsigned)(s->disk>>32);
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
    for (unsigned i=0;i<7;++i) if (strlen(out->row[i])>25) {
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
    for (unsigned i=0;i<7;i++) if (text->row[i][0]) {
        bool trace=(i==5 && text->row[i][0]=='B') || (i==6 && text->worker);
        bool warning=!trace && (i>=5 || (text->alert && i>=2));
        label(fb,SIDE,650+i*90,8,i==0 ? MINT : warning ? AMBER : WHITE,text->row[i]);
    }
    return true;
}
