// SPDX-License-Identifier: MIT
// Eyes and hands over the lab cable: a picture of the screen, and a finger that
// goes from one place to another. The picture is packed as QOI (qoiformat.org,
// a public format), which the Mac can write out as PNG. No hardware here.
// tests/hands.c unpacks pictures and follows fingers.
#pragma once
#include "coral_contacts.h"

// Who touched last. A person's sign goes soon. The Mac's stays between two of its
// steps, which are often many seconds apart, so that nobody reaches in between.
enum hands_who { HANDS_NOBODY, HANDS_PERSON, HANDS_MAC };
enum { HANDS_PERSON_MS=5000, HANDS_MAC_MS=30000 };
// Milliseconds of the last touch of each, 0 for never.
static inline enum hands_who hands_sign(uint64_t now,uint64_t person,uint64_t mac)
{
    bool here=person && now-person<HANDS_PERSON_MS,there=mac && now-mac<HANDS_MAC_MS;
    if (here && (!there || person>=mac)) return HANDS_PERSON;
    return there ? HANDS_MAC : here ? HANDS_PERSON : HANDS_NOBODY;
}

enum { HANDS_MAGIC=0x53484f55, HANDS_HEAD=28, HANDS_TORN=1, HANDS_FINGER=CORAL_FINGERS-1, HANDS_LONGEST=10000 };
// What comes before the packed picture. The size is always known, a picture only after a request.
// quiet: milliseconds since a person touched the screen, HANDS_NEVER at most.
enum { HANDS_NEVER=1000000 };
struct coral_shot { uint32_t magic,wide,high,bytes,light,flags,quiet; };
static inline uint32_t hands_quiet(uint64_t now,uint64_t person)
{
    return person && now-person<HANDS_NEVER ? (uint32_t)(now-person) : HANDS_NEVER;
}
_Static_assert(sizeof(struct coral_shot)==HANDS_HEAD,"the Mac reads the same");

// At most this much: four bytes for a pixel that is like no other before it.
static inline uint32_t hands_room(uint32_t wide,uint32_t high) { return 14+wide*high*4+8; }

// Pixels are 0x??RRGGBB, without padding. The number of bytes written.
static inline uint32_t hands_pack(uint8_t *out,const uint32_t *pixels,uint32_t wide,uint32_t high)
{
    uint32_t seen[64]={0},last=0,at=0,run=0,all=wide*high;
    const uint8_t head[14]={'q','o','i','f',(uint8_t)(wide>>24),(uint8_t)(wide>>16),(uint8_t)(wide>>8),(uint8_t)wide,
                            (uint8_t)(high>>24),(uint8_t)(high>>16),(uint8_t)(high>>8),(uint8_t)high,3,0};
    for (unsigned i=0;i<14;i++) out[at++]=head[i];
    for (unsigned i=0;i<64;i++) seen[i]=1u<<24;             // No pixel looks like this
    for (uint32_t i=0;i<all;i++) {
        uint32_t p=pixels[i]&0xffffffu;
        if (p==last) {
            if (++run==62 || i+1==all) { out[at++]=(uint8_t)(0xc0|(run-1)); run=0; }
            continue;
        }
        if (run) { out[at++]=(uint8_t)(0xc0|(run-1)); run=0; }
        uint8_t r=(uint8_t)(p>>16),g=(uint8_t)(p>>8),b=(uint8_t)p;
        unsigned place=(r*3u+g*5u+b*7u+255u*11u)%64;
        if (seen[place]==p) out[at++]=(uint8_t)place;
        else {
            seen[place]=p;
            int dr=(int8_t)(r-(uint8_t)(last>>16)),dg=(int8_t)(g-(uint8_t)(last>>8)),db=(int8_t)(b-(uint8_t)last);
            int rg=dr-dg,bg=db-dg;
            if (dr>=-2 && dr<2 && dg>=-2 && dg<2 && db>=-2 && db<2)
                out[at++]=(uint8_t)(0x40|(dr+2)<<4|(dg+2)<<2|(db+2));
            else if (dg>=-32 && dg<32 && rg>=-8 && rg<8 && bg>=-8 && bg<8) {
                out[at++]=(uint8_t)(0x80|(dg+32));
                out[at++]=(uint8_t)((rg+8)<<4|(bg+8));
            } else { out[at++]=0xfe; out[at++]=r; out[at++]=g; out[at++]=b; }
        }
        last=p;
    }
    for (unsigned i=0;i<7;i++) out[at++]=0;
    out[at++]=1;
    return at;
}

// One finger from a place to another in ms, then still for hold. The cable asks and
// waits while it is on its way. The touch thread alone moves it.
struct coral_hand {
    uint16_t from[2],to[2];
    unsigned ms,hold;
    unsigned wanted,done;       // Gestures asked for and finished
    bool down;
    uint64_t began;             // Milliseconds
};
static inline bool hands_busy(const struct coral_hand *h)
{
    return __atomic_load_n(&h->wanted,__ATOMIC_ACQUIRE)!=__atomic_load_n(&h->done,__ATOMIC_ACQUIRE);
}
static inline bool hands_ask(struct coral_hand *h,unsigned ms,unsigned hold)
{
    if (hands_busy(h) || ms>HANDS_LONGEST || hold>HANDS_LONGEST || ms+hold<20 || ms+hold>HANDS_LONGEST) return false;
    h->ms=ms;
    h->hold=hold;
    __atomic_store_n(&h->wanted,h->wanted+1,__ATOMIC_RELEASE);
    return true;
}
static inline unsigned hands_between(unsigned a,unsigned b,uint64_t t,unsigned ms)
{
    if (!ms || t>=ms) return b;
    return (unsigned)((int64_t)a+((int64_t)b-(int64_t)a)*(int64_t)t/(int64_t)ms);
}
// The next change of the finger, if any. At most one a look.
static inline struct coral_sample hands_step(struct coral_hand *h,struct coral_contacts *state,uint64_t now)
{
    struct coral_sample s={.action=CONTACT_NONE,.id=HANDS_FINGER};
    struct coral_point *p=&state->finger[HANDS_FINGER];
    if (!hands_busy(h)) return s;
    if (!h->down) {
        if (p->down) return s;                              // A tenth real finger. It goes first
        p->x=h->from[0];
        p->y=h->from[1];
        p->edge=contact_edge(p->x,p->y);
        p->down=h->down=true;
        h->began=now;
        s.action=CONTACT_DOWN;
    } else {
        uint64_t t=now-h->began;
        unsigned x=hands_between(h->from[0],h->to[0],t,h->ms),y=hands_between(h->from[1],h->to[1],t,h->ms);
        if (x!=p->x || y!=p->y) {
            p->x=x;
            p->y=y;
            s.action=CONTACT_MOVE;
        } else if (t>=h->ms+h->hold) {
            p->down=h->down=false;
            s.action=CONTACT_UP;
            __atomic_store_n(&h->done,h->done+1,__ATOMIC_RELEASE);
        }
    }
    s.x=p->x;
    s.y=p->y;
    return s;
}
