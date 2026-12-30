// SPDX-License-Identifier: MIT
// Live pictures: which piece of memory is written, waits or is read, and what an
// exposure is for each sensor. No hardware here. tests/live.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>

// The writer takes a new address where a frame begins and says when it has. One
// piece is written, one is promised for the next frame, one can be read.
enum { RING=3 };
enum coral_place { PLACE_FREE, PLACE_WRITTEN, PLACE_PROMISED, PLACE_READY, PLACE_READ };
struct coral_ring {
    struct { enum coral_place is; uint64_t sequence; } place[RING];
    int writing,promised;                       // -1: none
    uint64_t done,lost;
};
static inline void coral_ring_start(struct coral_ring *r)
{
    *r=(struct coral_ring){.writing=-1,.promised=0};
    r->place[0].is=PLACE_PROMISED;
}
// A place for the frame after this one, to be given to the writer. -1 if one is given already.
static inline int coral_ring_promise(struct coral_ring *r)
{
    int best=-1;
    if (r->promised>=0) return -1;
    for (int i=0;i<RING;i++) {
        enum coral_place is=r->place[i].is;
        if (is!=PLACE_FREE && is!=PLACE_READY) continue;
        if (best<0 || r->place[i].sequence<r->place[best].sequence) best=i;
    }
    if (best>=0) { r->place[best].is=PLACE_PROMISED; r->promised=best; }
    return best;
}
// The writer has taken the promised address: a frame has begun.
static inline void coral_ring_began(struct coral_ring *r)
{
    if (r->promised<0) return;
    if (r->writing>=0 && r->place[r->writing].is==PLACE_WRITTEN) r->place[r->writing].is=PLACE_FREE;    // Its end was missed
    r->writing=r->promised;
    r->place[r->writing].is=PLACE_WRITTEN;
    r->promised=-1;
}
// A frame has ended. Its place, or -1: without another place the next one goes over it.
static inline int coral_ring_ended(struct coral_ring *r)
{
    int at=r->writing;
    r->done++;
    if (at<0 || r->promised<0 || r->place[at].is!=PLACE_WRITTEN) { r->lost++; return -1; }
    r->place[at].is=PLACE_READY;
    r->place[at].sequence=r->done;
    r->writing=-1;
    return at;
}
// The newest one after a number.
static inline int coral_ring_take(struct coral_ring *r,uint64_t after)
{
    int best=-1;
    for (int i=0;i<RING;i++)
        if (r->place[i].is==PLACE_READY && r->place[i].sequence>after && (best<0 || r->place[i].sequence>r->place[best].sequence)) best=i;
    if (best>=0) r->place[best].is=PLACE_READ;
    return best;
}
static inline void coral_ring_give(struct coral_ring *r,int at) { if (r->place[at].is==PLACE_READ) r->place[at].is=PLACE_READY; }

// ---- exposure ------------------------------------------------------------------
// iOS counts gain in steps of 1/256. These sensors take full-full/gain.
enum { GAIN_ONE=256, GAIN_MOST=4096, EXPOSE_MARGIN=20 };
struct coral_exposure { uint32_t lines,gain,frame; };
static inline uint16_t coral_gain_code(uint32_t gain,uint32_t full)
{
    if (gain<GAIN_ONE) gain=GAIN_ONE;
    if (gain>GAIN_MOST) gain=GAIN_MOST;
    return (uint16_t)(full-(full*GAIN_ONE+gain/2)/gain);
}
// The shortest frame, in lines: what the mode has, but no more than thirty a second.
// A phone at sixty reads twice the memory for half the light.
static inline uint32_t coral_frame_least(uint32_t frame,uint32_t fps1000) { return fps1000>30500 ? (uint32_t)(((uint64_t)frame*fps1000+29999)/30000) : frame; }
static inline uint32_t coral_line_ns(uint32_t frame,uint32_t fps1000) { return (uint32_t)(1000000000000ull/((uint64_t)frame*fps1000)); }
// The same light through another lens: time and gain, and how much more light the one had than the other.
static inline struct coral_exposure coral_exposure_carry(struct coral_exposure was,uint32_t was_ns,uint32_t ns,unsigned times4)
{
    uint64_t gain=(uint64_t)was.gain*times4/4;
    return (struct coral_exposure){.lines=ns ? (uint32_t)((uint64_t)was.lines*was_ns/ns) : was.lines,.gain=gain>GAIN_MOST ? GAIN_MOST : (uint32_t)gain};
}
static inline struct coral_exposure coral_exposure(struct coral_exposure ask,uint32_t least)
{
    uint32_t most=least*4>0xfff0 ? 0xfff0 : least*4;
    if (ask.frame<least) ask.frame=least;
    if (ask.lines>most-EXPOSE_MARGIN) ask.lines=most-EXPOSE_MARGIN;
    if (ask.lines<4) ask.lines=4;
    if (ask.frame<ask.lines+EXPOSE_MARGIN) ask.frame=ask.lines+EXPOSE_MARGIN;
    if (ask.frame>most) ask.frame=most;
    ask.gain=ask.gain<GAIN_ONE ? GAIN_ONE : ask.gain>GAIN_MOST ? GAIN_MOST : ask.gain;
    return ask;
}
