// SPDX-License-Identifier: MIT
// Fixed numeric observations only. No control over display power or watchdogs.
#pragma once
#define CORAL_DISPLAY_LOG "kern.hakios.coral_display"
enum coral_display_event {
    CORAL_BL_INSTALLED, CORAL_BL_REJECTED, CORAL_BL_REQUEST, CORAL_BL_DONE, CORAL_BL_COUNT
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
// Each counter occupies one byte. A single snapshot is safe during panic.
static inline bool coral_display_record(unsigned *state,unsigned event)
{
    if (event>=CORAL_BL_COUNT) return false;
    unsigned shift=8*event;
    unsigned before=__atomic_load_n(state,__ATOMIC_RELAXED);
    while (((before>>shift)&255)!=255) {
        unsigned after=before+(1u<<shift);
        if (__atomic_compare_exchange_n(state,&before,after,false,
                                        __ATOMIC_RELEASE,__ATOMIC_RELAXED)) break;
    }
    return true;
}

static inline void coral_display_line(char line[32],unsigned v)
{
    snprintf(line,32,"BL I%u X%u R%u D%u",v&255,(v>>8)&255,(v>>16)&255,v>>24);
}
#endif
