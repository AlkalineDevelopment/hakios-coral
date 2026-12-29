// SPDX-License-Identifier: MIT
// When the panel runs at 90 Hz and when at 60. The limit for a dim panel is the
// factory image's: below brightness 74 of 255 in the dark it never changes the
// rate, since this panel visibly flickers at that, and stays at 90. Here the
// surrounding light is not asked, so a dim panel always stays at 90.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
    CORAL_RATE_HOLD_MS=2000,    // 90 Hz goes on this long after the last touch or movement
    CORAL_RATE_GAP_US=25000,    // Frames closer than this belong to a movement. Films at 30 a second do not
    CORAL_RATE_RUN=3,           // Such frames in a row, so that a clock's change is none
    CORAL_RATE_DIM=300,         // 74 of 255, of the panel's 1023
    CORAL_RATE_BRIGHT=340,      // And bright again from here, not back and forth while the light fades
};
struct coral_motion { uint64_t last_us; unsigned run; };

// One more frame. True while the picture moves.
static inline bool coral_motion_frame(struct coral_motion *m,uint64_t now_us)
{
    m->run=m->last_us && now_us>=m->last_us && now_us-m->last_us<CORAL_RATE_GAP_US ? m->run+1 : 1;
    m->last_us=now_us;
    if (m->run>CORAL_RATE_RUN) m->run=CORAL_RATE_RUN;
    return m->run==CORAL_RATE_RUN;
}
static inline bool coral_rate_dim(bool was,uint32_t light)
{
    return light<(was ? CORAL_RATE_BRIGHT : CORAL_RATE_DIM);
}
// Milliseconds that 90 Hz still has to go on. Zero allows 60.
static inline uint64_t coral_rate_left(uint64_t now_ms,uint64_t touch_ms,uint64_t moved_ms)
{
    uint64_t last=touch_ms>moved_ms ? touch_ms : moved_ms;
    if (last>=now_ms) return CORAL_RATE_HOLD_MS;
    return now_ms-last<CORAL_RATE_HOLD_MS ? CORAL_RATE_HOLD_MS-(now_ms-last) : 0;
}
