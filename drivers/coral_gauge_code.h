// SPDX-License-Identifier: APSL-2.0
// Results of one gauge poll, apart from the bus that produced them.
#pragma once

struct coral_gauge_bus {
    vm_offset_t gcc, south, se7;
};

struct coral_gauge_sample {
    unsigned detail;
    int centigrade100;
    unsigned mv, percent;
    int ma;             // Into the battery. Zero also when it could not be read
};

enum coral_gauge_code {
    FG_OK, FG_UNMAPPED, FG_PINS, FG_LINES, FG_VOTES, FG_DFS, FG_CLOCK,
    FG_PROTOCOL, FG_FIFO, FG_BUSY, FG_SETUP, FG_MUX, FG_READ, FG_MODEL,
    FG_STATUS, FG_RANGE, FG_RESTORE
};

// A bus, clock or pin state can pass by the next look. Missing mappings and
// a pin or clock vote that could not be put back cannot. A temperature out
// of range (registers 0x1b and 0x08) is an answer, not a failed reading.
static inline bool coral_gauge_transient(unsigned code,unsigned detail)
{
    return code && code!=FG_UNMAPPED && code!=FG_RESTORE &&
        !(code==FG_RANGE && (detail==0x1b || detail==0x08));
}
