// SPDX-License-Identifier: MIT
// Pure state transitions for the RAM trial's software watchdog. The caller
// serializes each transition and supplies absolute timestamps in Mach ticks.
#pragma once

// Only the leading failure can name the expired service. Later status
// lines can describe healthy processes. Never return a pointer into IPC.
static inline const char *coral_watch_target(const char *bytes, unsigned length)
{
    static const char clause[]="no successful checkins from ";
    static const char *const services[]={
        "backboardd", "SpringBoard", "runningboardd", "thermalmonitord",
        "logd", "wifid", "configd", "mediaserverd", "powerd", "notifyd",
        "symptomsd", "CommCenter", "audiomxd", "WindowServer"
    };
    if (bytes && length<=2048) {
        for (unsigned i=0; i+sizeof(clause)<=length; i++) {
            if (!bytes[i] || bytes[i]=='\r' || bytes[i]=='\n') break;
            if (memcmp(bytes+i,clause,sizeof(clause)-1)) continue;
            unsigned start=i+sizeof(clause)-1;
            for (unsigned s=0; s<sizeof(services)/sizeof(services[0]); s++) {
                unsigned n=(unsigned)strlen(services[s]);
                if (start+n>=length || memcmp(bytes+start,services[s],n)) continue;
                char end=bytes[start+n];
                if (!end || end==' ' || end==',' || end=='\n' || end=='\r') return services[s];
            }
            break;
        }
    }
    return "unknown";
}

// Terminal labels are literals. Never retain a pointer into a service message.
static inline const char *coral_watch_failure(const char *target)
{
    if (!strcmp(target,"backboardd")) return "PANIC WD BACKBOARD";
    if (!strcmp(target,"SpringBoard")) return "PANIC WD SPRINGBOARD";
    if (!strcmp(target,"runningboardd")) return "PANIC WD RUNNINGBD";
    if (!strcmp(target,"thermalmonitord")) return "PANIC WD THERMAL";
    return "PANIC WD SERVICE";
}

// watchdogd can append thermalmonitord's missing-sensor list after the
// first failure. Preserve only identifiers from the N104AP sensor map.
// Never retain the 2 KiB message or use the result to feed the watchdog.
static const char coral_sensor_ids[][5]={
    "TG0B","TG0V","mic2","Prs0","TP1A","TP2C","TP3R","TP4H","TP5d","TP0Z","TN0n","Tarc",
    "Th0a","Th0f","Th0x","Th1a","Th1f","Th1x","Th2a","Th2f","Th2x",
    "Tc0a","Tc0f","Tc0x","Tc1a","Tc1f","Tc1x","Tc2a","Tc2f","Tc2x",
    "Ts0a","Ts0f","Ts0x","Ts3a","Ts3f","Ts3x","Ta0a","Ta0f","Ta0x",
    "Tp1a","Tp1f","Tp1x","Tp4a","Tp4f","Tp4x","Tg2x","Tg2a","Tg2f","Tg3a","Tg3f"
};
enum { CORAL_SENSOR_COUNT=sizeof(coral_sensor_ids)/sizeof(coral_sensor_ids[0]) };
#define CORAL_SENSOR_FIELD (1ULL<<63)
#define CORAL_SENSOR_OTHER (1ULL<<62)

static inline uint64_t coral_watch_sensors(const char *bytes, unsigned length)
{
    static const char marker[]="Missing sensor(s):";
    if (!bytes || length>2048) return 0;
    unsigned end=0;
    while (end<length && bytes[end]) end++;
    for (unsigned i=0; i+sizeof(marker)-1<=end; ++i) {
        if (memcmp(bytes+i,marker,sizeof(marker)-1)) continue;
        uint64_t bits=CORAL_SENSOR_FIELD;
        i+=sizeof(marker)-1;
        while (i<end && bytes[i]!='\r' && bytes[i]!='\n') {
            if (bytes[i]==' ' || bytes[i]==',' || bytes[i]=='\t') { i++; continue; }
            unsigned start=i;
            while (i<end && bytes[i]!=' ' && bytes[i]!=',' && bytes[i]!='\t' &&
                   bytes[i]!='\r' && bytes[i]!='\n') i++;
            unsigned index=0;
            if (i-start==4 && i<length) {
                for (; index<CORAL_SENSOR_COUNT; ++index) {
                    if (memcmp(bytes+start,coral_sensor_ids[index],4)==0) break;
                }
            } else index=CORAL_SENSOR_COUNT;
            bits|=index==CORAL_SENSOR_COUNT ? CORAL_SENSOR_OTHER : 1ULL<<index;
        }
        return bits;
    }
    return 0;
}

// The panel has uppercase glyphs only. A '+' marks additional or unknown
// entries. Absence of the field does not establish that all sensors work.
static inline void coral_sensor_label(uint64_t bits, char out[32])
{
    unsigned used=0;
    if (!(bits&CORAL_SENSOR_FIELD)) { out[0]=0; return; }
    memcpy(out,"MISS",4);
    used=4;
    bits&=~CORAL_SENSOR_FIELD;
    for (unsigned i=0; i<CORAL_SENSOR_COUNT && used<29; ++i) {
        if (!(bits&(1ULL<<i))) continue;
        bits&=~(1ULL<<i);
        out[used++]=' ';
        for (unsigned j=0; j<4; ++j) {
            char c=coral_sensor_ids[i][j];
            out[used++]=c>='a' && c<='z' ? (char)(c-'a'+'A') : c;
        }
    }
    if (bits) out[used++]='+';
    else if (used==4) out[used++]='-';
    out[used]=0;
}

enum coral_watch_request {
    CORAL_WD_INVALID, CORAL_WD_ENABLED, CORAL_WD_BEAT, CORAL_WD_REPORT,
    CORAL_WD_DEFANGED, CORAL_WD_IOKIT, CORAL_WD_UNSUPPORTED
};

static inline enum coral_watch_request
coral_watch_method(unsigned selector, unsigned scalar_in, unsigned scalar_out,
                   unsigned bytes_in, unsigned bytes_out)
{
    if (scalar_in) return CORAL_WD_INVALID;
    switch (selector) {
    case 0:
    case 5:
        if (scalar_out!=1 || bytes_in || bytes_out) return CORAL_WD_INVALID;
        return selector ? CORAL_WD_DEFANGED : CORAL_WD_ENABLED;
    case 1:
        return scalar_out || bytes_in || bytes_out ? CORAL_WD_INVALID : CORAL_WD_BEAT;
    case 2:
        return scalar_out || bytes_in!=2048 || bytes_out ? CORAL_WD_INVALID : CORAL_WD_REPORT;
    case 9:
        return scalar_out || bytes_in || bytes_out!=2 ? CORAL_WD_INVALID : CORAL_WD_IOKIT;
    default:
        return CORAL_WD_UNSUPPORTED;
    }
}

struct coral_heartbeat {
    uint64_t deadline;
    unsigned count;
    bool expired;
};

static inline bool coral_watch_due(struct coral_heartbeat *state, uint64_t now)
{
    if (now>=state->deadline) state->expired=true;
    return state->expired;
}

static inline bool coral_watch_beat(struct coral_heartbeat *state, uint64_t now, uint64_t next)
{
    if (coral_watch_due(state,now) || next<=now) return false;
    state->deadline=next;
    ++state->count;
    return true;
}
