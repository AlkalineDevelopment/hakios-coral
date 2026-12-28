// SPDX-License-Identifier: MIT
// Included after coral_boot_log.h and the panel glyphs.
#pragma once
#include "coral_return.h"

enum { CORAL_SB_JETSAM=1, CORAL_SB_BACKLIGHT=32 };
struct coral_sb_exits {
    uint64_t first,last;
};

// Only keep a specific display mode attribution if the committed reason
// names that watchdog. Namespace 32 alone also covers other backlight faults.
static inline void coral_save_sb_exit(struct coral_sb_exits *exits,unsigned pid,
    unsigned status,unsigned ns,uint64_t code,const char *desc,size_t len)
{
    if (!pid || pid>99999 || status>511) return;
    unsigned detail=0;
    if (ns==CORAL_SB_JETSAM) detail=code<255 ? (unsigned)code : 255;
    if (ns==CORAL_SB_BACKLIGHT && desc) {
        size_t n=0;
        while (n<len && n<512 && desc[n] && desc[n]!='\n' && desc[n]!='\r') ++n;
        if (coral_span_has(desc,n,"BLS CB_DM watchdog:")) detail=1;
        else if (coral_span_has(desc,n,"BLS CB_DM_SI watchdog:")) detail=2;
    }
    // PID (17), exit status or signal (9), namespace (8), allowlisted detail (8).
    uint64_t v=pid|((uint64_t)status<<17)|((uint64_t)(ns>255 ? 255 : ns)<<26)|
        ((uint64_t)detail<<34);
    uint64_t empty=0;
    __atomic_compare_exchange_n(&exits->first,&empty,v,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
    __atomic_store_n(&exits->last,v,__ATOMIC_RELEASE);
}

static inline void coral_sb_line(char line[32],uint64_t value)
{
    unsigned status=(unsigned)(value>>17)&511,ns=(unsigned)(value>>26)&255;
    unsigned detail=(unsigned)(value>>34)&255;
    char suffix[12]={0};
    if (ns==CORAL_SB_JETSAM) snprintf(suffix,sizeof(suffix)," J%u",detail);
    if (ns==CORAL_SB_BACKLIGHT)
        snprintf(suffix,sizeof(suffix)," %s",detail==1 ? "CB DM" : detail==2 ? "CB DM SI" : "BLS");
    snprintf(line,32,"SB%u %c%u N%u%s",(unsigned)value&0x1ffff,
             status&256 ? 'S' : 'R',status&255,ns,suffix);
}

// The camera preview can crop the top three rows. Once graphics took over,
// reuse the four startup check rows on the final report, never a live surface.
static inline void coral_return_rows(volatile uint32_t *fb,
    const struct coral_return_info *info,uintptr_t base,uintptr_t end,
    const struct coral_sb_exits *exits,unsigned dm,unsigned wrappers,unsigned failures)
{
    char line[32],site[16];
    bool known=coral_panic_index(base,end,info->caller,site);
    snprintf(line,sizeof(line),"RET %s %c %uK/%uK",known ? site+5 : "NA",
        info->panic ? 'P' : 'R',(unsigned)((info->text+1023)/1024),
        (unsigned)((info->used+1023)/1024));
    label(fb,SIDE,680,8,WHITE,line);
    uint64_t last=__atomic_load_n(&exits->last,__ATOMIC_ACQUIRE);
    uint64_t first=__atomic_load_n(&exits->first,__ATOMIC_ACQUIRE);
    if (first) {
        coral_sb_line(line,first);
        label(fb,SIDE,830,8,AMBER,line);
        if (last && last!=first) {
            coral_sb_line(line,last);
            label(fb,SIDE,980,8,AMBER,line);
        }
    } else label(fb,SIDE,830,8,WHITE,"SB NO EXIT SEEN");
    int n=snprintf(line,sizeof(line),"DM X%u PL X%u BAD%u",dm,wrappers,failures);
    label(fb,SIDE,1130,8,failures ? AMBER : WHITE,n>0 && n<=25 ? line : "COUNT OVERFLOW");
}
