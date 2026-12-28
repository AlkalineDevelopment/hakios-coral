// SPDX-License-Identifier: MIT
// Bounded postmortem records. Each complete event is one atomic word.
// No process, description, kernel address or task reference survives exit.
#pragma once

enum { CORAL_SB_JETSAM=1, CORAL_SB_BACKLIGHT=32, CORAL_EXIT_TIME_MAX=(1u<<22)-2 };

struct coral_exit_history {
    uint64_t first,last;
};

// 17 PID bits, 9 status (bit 8 marks a signal), 8 namespace, 8 allowlisted
// detail, 22 seconds plus one. Zero time field means unknown, never wrap.
static inline uint64_t coral_exit_record(unsigned pid,unsigned status,unsigned ns,uint64_t code,
                                         const char *desc,size_t len,unsigned seconds)
{
    if (!pid || pid>99999 || status>511) return 0;
    unsigned detail=0;
    if (ns==CORAL_SB_JETSAM) detail=code<255 ? (unsigned)code : 255;
    if (ns==CORAL_SB_BACKLIGHT && desc) {
        size_t n=0;
        while (n<len && n<512 && desc[n] && desc[n]!='\n' && desc[n]!='\r') ++n;
        if (coral_span_has(desc,n,"BLS CB_DM watchdog:")) detail=1;
        else if (coral_span_has(desc,n,"BLS CB_DM_SI watchdog:")) detail=2;
    }
    uint64_t at=seconds<=CORAL_EXIT_TIME_MAX ? seconds+1 : 0;
    return pid|((uint64_t)status<<17)|((uint64_t)(ns>255 ? 255 : ns)<<26)|
           ((uint64_t)detail<<34)|(at<<42);
}

static inline void coral_save_exit(struct coral_exit_history *exits,uint64_t v)
{
    if (!v) return;
    uint64_t empty=0;
    __atomic_compare_exchange_n(&exits->first,&empty,v,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
    __atomic_store_n(&exits->last,v,__ATOMIC_RELEASE);
}

static inline void coral_exit_line(char line[32],const char *tag,uint64_t value)
{
    unsigned status=(unsigned)(value>>17)&511,ns=(unsigned)(value>>26)&255;
    unsigned detail=(unsigned)(value>>34)&255;
    char suffix[12]={0};
    if (ns==CORAL_SB_JETSAM) snprintf(suffix,sizeof(suffix)," J%u",detail);
    if (ns==CORAL_SB_BACKLIGHT)
        snprintf(suffix,sizeof(suffix)," %s",detail==1 ? "CB DM" : detail==2 ? "CB DM SI" : "BLS");
    snprintf(line,32,"%s%u %c%u N%u%s",tag,(unsigned)value&0x1ffff,
             status&256 ? 'S' : 'R',status&255,ns,suffix);
}

// A downward vote is a transition, not a measure of time at reduced speed.
// Count valid existing one-second OSM samples per domain. Independent of
// clock control. Stop counting on saturation rather than wrapping to 0%.
static inline void coral_count_vote(uint64_t *stat,unsigned request,unsigned maximum)
{
    if (!request || !maximum || request>maximum) return;
    uint64_t before=__atomic_load_n(stat,__ATOMIC_RELAXED);
    if ((unsigned)before==UINT32_MAX) return;
    __atomic_store_n(stat,before+1+((uint64_t)(request<maximum)<<32),__ATOMIC_RELEASE);
}

// One sampler owns this baseline. Follow the oldest visible wrapper.
// A PID can be reused. A gap breaks the observation.
struct coral_worker {
    uint64_t uid,cpu_ms;
    unsigned pid,seconds;
};

static inline uint64_t coral_worker_span(struct coral_worker *base,struct coral_worker now)
{
    if (!now.uid || !now.pid || now.pid>99999 || base->uid!=now.uid ||
        base->pid!=now.pid || base->seconds>now.seconds || base->cpu_ms>now.cpu_ms) {
        *base=now;
        return 0;
    }
    unsigned wall=now.seconds-base->seconds;
    uint64_t tenths=(now.cpu_ms-base->cpu_ms)/100;
    if (wall>0x1fffff || tenths>0x3ffffff) return 0;
    return ((uint64_t)wall<<43)|(tenths<<17)|now.pid;
}

static inline void coral_worker_line(char out[40],uint64_t span)
{
    unsigned cpu=(unsigned)(span>>17)&0x3ffffff;
    snprintf(out,40,"PL%u %uS CPU%u.%uS",(unsigned)span&0x1ffff,
             (unsigned)(span>>43),cpu/10,cpu%10);
}
