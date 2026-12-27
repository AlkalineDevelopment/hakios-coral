// SPDX-License-Identifier: MIT
// Pure state transitions for the RAM trial's software watchdog. The caller
// serializes each transition and supplies absolute timestamps in Mach ticks.
#pragma once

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
