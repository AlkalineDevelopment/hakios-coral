// SPDX-License-Identifier: APSL-2.0
// What the kernel says of the phone's sensors (HakiOS include/board/motion.h,
// version 3) and the arithmetic between that and iOS. No system calls here.
// Adapted from HakiOS inject.c, 2026-12-29, see NOTICE.md.
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { MOTION_ACCEL, MOTION_GYRO, MOTION_COMPASS, MOTION_LIGHT, MOTION_PROXIMITY, MOTION_STEPS, MOTION_PICKUP,
       MOTION_SENSORS, MOTION_VERSION=3, MOTION_RING=32, MOTION_HZ=52 };
struct motion_latest {
    uint32_t version,streaming,found,rate[MOTION_SENSORS];
    struct { uint64_t time,hub_time; uint32_t v[3]; int32_t accuracy; uint32_t count; } sample[MOTION_SENSORS];
};
struct motion_ring {
    uint32_t version,count[MOTION_SENSORS];
    struct { uint64_t time; uint32_t v[3]; int32_t accuracy; } sample[MOTION_SENSORS][MOTION_RING];
};
_Static_assert(sizeof(struct motion_latest)==40+7*40 && sizeof(struct motion_ring)==32+7*32*24,"kernel's layout");

static inline float motion_float(uint32_t bits) { float f; memcpy(&f,&bits,sizeof(f)); return f; }

// The samples that came since the last look, the newest MOTION_RING at most.
// Sample number n, from 1, is at (n-1)%MOTION_RING.
static inline unsigned motion_fresh(uint32_t count,uint32_t *seen,uint32_t *first)
{
    uint32_t n=count-*seen;
    if (n>MOTION_RING) n=MOTION_RING;
    *first=count-n+1;
    *seen=count;
    return n;
}

// Android has x right, y up and z out of the screen, and reads +9.8 on z flat
// on its back. Apple has the same axes, the opposite sign, and counts in g.
#define MOTION_G 9.80665
#define MOTION_DEGREES 57.29577951308232 // in a radian

// UIDeviceOrientation: 1 portrait, 2 upside down, 3 and 4 landscape, 5 face up,
// 6 face down. Between two of them, and until a new one has lasted, the last
// one stands. A shake must not turn the screen.
struct motion_facing { int now,next; unsigned held; };
static inline int motion_orientation(struct motion_facing *s,double x,double y,double z)
{
    double ax=fabs(x),ay=fabs(y),az=fabs(z);
    int found=az>.85 ? (z<0 ? 5 : 6) : ay>.55 && ay>1.3*ax ? (y<0 ? 1 : 2) : ax>.55 && ax>1.3*ay ? (x<0 ? 3 : 4) : s->now;
    if (found!=s->next) { s->next=found; s->held=0; }
    if (found!=s->now && (++s->held>=MOTION_HZ/6 || !s->now)) s->now=found;
    return s->now;
}

// Raise to Wake. The hub has no such gesture for us, so: the phone lay flat for
// a second and within two it is held up to a person. 1 raised, 2 laid down again.
struct motion_lift { unsigned flat,left,held; bool armed,up; };
static inline int motion_raise(struct motion_lift *s,double x,double y,double z)
{
    if (fabs(z)>.92) {
        s->held=s->left=0;
        if (s->flat<MOTION_HZ && ++s->flat==MOTION_HZ) {
            s->armed=true;
            if (s->up) { s->up=false; return 2; }
        }
        return 0;
    }
    s->flat=0;
    if (!s->armed) return 0;
    if (++s->left>2*MOTION_HZ) { s->armed=false; return 0; }
    s->held=y<-.4 && y>-1.3 && fabs(x)<.35 && z<.2 ? s->held+1 : 0;
    if (s->held<MOTION_HZ/10) return 0;
    s->armed=false;
    s->up=true;
    return 1;
}

// ---- the compass's calibration -----------------------------------------------------
// The phone's own magnetism, as iOS worked it out: microtesla on each axis, and how
// sure it is, 0 to 3. Version 1 was worked out with a gyroscope 57 times too slow.
struct compass_kept { uint32_t version; int32_t level; float bias[3]; };
enum { COMPASS_KEPT=2, COMPASS_SURE=3 };

static inline bool compass_sound(const struct compass_kept *k)
{
    if (k->version!=COMPASS_KEPT || k->level<1 || k->level>COMPASS_SURE) return false;
    for (int i=0;i<3;i++) if (!(fabsf(k->bias[i])<5000)) return false; // the sensor's range, and no NaN
    return true;
}

// True when what iOS has now is worth writing down over what is kept.
static inline bool compass_better(const struct compass_kept *kept,const struct compass_kept *now)
{
    if (!compass_sound(now) || now->level<COMPASS_SURE) return false;
    if (!compass_sound(kept)) return true;
    for (int i=0;i<3;i++) if (fabsf(now->bias[i]-kept->bias[i])>1) return true;
    return false;
}
