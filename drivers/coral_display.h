// SPDX-License-Identifier: MIT
// Fixed numeric observations only. No control over display power or watchdogs.
#pragma once
#define CORAL_DISPLAY_LOG "kern.hakios.coral_display"
// Four saturating counters to a word: panel transitions, SpringBoard's
// activation and Setup answers, the first poster, the EDR service and the
// pictures drawn in place of the wallpaper's stripes.
enum coral_display_event {
    CORAL_BL_INSTALLED, CORAL_BL_REJECTED, CORAL_BL_REQUEST, CORAL_BL_DONE, CORAL_BL_COUNT,
    CORAL_UI_INSTALLED=4, CORAL_UI_REJECTED, CORAL_UI_ACTIVATED, CORAL_UI_SETUP,
    CORAL_PB_INSTALLED=8, CORAL_PB_REJECTED, CORAL_PB_REPLACED,
    CORAL_EDR_STARTED=12, CORAL_EDR_REJECTED, CORAL_WP_DRAWN, CORAL_DICTATION_STARTED, CORAL_DISPLAY_EVENTS,
    CORAL_DISPLAY_WORDS=4
};

#ifdef CORAL_DISPLAY_COMPONENT
#ifdef CORAL_DISPLAY_TEST
extern void coral_display_notify(unsigned event);
#else
static inline void coral_display_notify(unsigned event)
{
    int saved=errno;
    (void)sysctlbyname(CORAL_DISPLAY_LOG,NULL,NULL,&event,sizeof(event));
    errno=saved;
}
#endif
#else
// One program may report each group. NULL means there is no such event.
static inline const char *coral_display_source(unsigned event)
{
    if (event<=CORAL_UI_SETUP) return "SpringBoard";
    if (event<=CORAL_PB_REPLACED) return "PosterBoard";
    if (event==CORAL_WP_DRAWN) return "CollectionsPoster";
    if (event==CORAL_DICTATION_STARTED) return "Spotlight";
    return event==CORAL_EDR_STARTED || event==CORAL_EDR_REJECTED ? "backboardd" : NULL;
}

// Each counter occupies one byte. A single snapshot is safe during panic.
static inline bool coral_display_record(unsigned state[CORAL_DISPLAY_WORDS],unsigned event)
{
    if (!coral_display_source(event)) return false;
    unsigned shift=8*(event%4);
    state+=event/4;
    unsigned before=__atomic_load_n(state,__ATOMIC_RELAXED);
    while (((before>>shift)&255)!=255) {
        unsigned after=before+(1u<<shift);
        if (__atomic_compare_exchange_n(state,&before,after,false,
                                        __ATOMIC_RELEASE,__ATOMIC_RELAXED)) break;
    }
    return true;
}

static inline void coral_display_copy(unsigned out[CORAL_DISPLAY_WORDS],const unsigned *state)
{
    for (unsigned i=0;i<CORAL_DISPLAY_WORDS;i++) out[i]=__atomic_load_n(state+i,__ATOMIC_ACQUIRE);
}

static inline bool coral_display_hooks(const unsigned v[CORAL_DISPLAY_WORDS])
{
    return v[1] || v[2] || v[3];
}

static inline void coral_display_line(char line[32],unsigned v)
{
    snprintf(line,32,"BL I%u X%u R%u D%u",v&255,(v>>8)&255,(v>>16)&255,v>>24);
}

// Installed/rejected, then uses. A is an activation answer, S a refused
// reason for Setup, R a replaced first poster, E the libEDR service.
static inline void coral_ui_line(char line[32],unsigned v)
{
    snprintf(line,32,"UI%u/%u A%u S%u",v&255,(v>>8)&255,(v>>16)&255,v>>24);
}
static inline void coral_poster_line(char line[32],unsigned poster,unsigned edr)
{
    snprintf(line,32,"PO%u/%u R%u E%u/%u",poster&255,(poster>>8)&255,(poster>>16)&255,
             edr&255,(edr>>8)&255);
}
#endif
