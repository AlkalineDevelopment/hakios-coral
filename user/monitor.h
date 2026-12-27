// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <stdbool.h>

// Only native ARM64 processes from our temporary open root use this channel.
enum { MONITOR_FD = 21, MONITOR_HISTORY = 32, MONITOR_SECONDS = 75 };
enum { SUMMARY, MEMORY, FILES, N_VIEWS };

struct sample {
    uint32_t pid, sequence, error, page_bytes;
    uint32_t free, active, inactive, wired;
    uint64_t memory, faults;
};
_Static_assert(sizeof(struct sample)==48,"Monitor IPC layout");

struct monitor {
    struct sample vm;
    unsigned history[MONITOR_HISTORY], records, seconds, view, visits, inputs;
    unsigned service, fault, transport, taps, swipes, keys, touch_error;
    unsigned finger, x, y, held, child_exit, file, read_error;
    bool touched, released;
};

static inline bool accept_sample(struct monitor *s, const struct sample *v)
{
    if (s->service<2 || v->pid!=s->service || v->error || v->sequence!=s->records+1 ||
        v->page_bytes!=16384 || v->memory!=(5119ULL<<20) || !v->wired ||
        v->free>v->memory/v->page_bytes || v->active>v->memory/v->page_bytes ||
        v->inactive>v->memory/v->page_bytes || v->wired>v->memory/v->page_bytes ||
        (s->records && v->faults<s->vm.faults)) return false;
    s->vm=*v;
    s->history[s->records++ % MONITOR_HISTORY]=v->free;
    return true;
}

struct volume_result;
int run_monitor(const struct volume_result *v);
bool draw_monitor(const struct volume_result *v, const struct monitor *s);
