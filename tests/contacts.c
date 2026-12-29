// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include "../drivers/coral_contacts.h"
#include "../drivers/coral_digitizer.h"
#include "../drivers/coral_report.h"

static struct coral_contacts contacts;

#ifdef CORAL_IOHID_READBACK
#include <CoreFoundation/CoreFoundation.h>
#include <string.h>
// The event service plug-in reads its queue with the Internal function. The
// public IOHIDEventCreateWithBytes also converts records from before iOS 26,
// so it accepts frames whose fingers never reach backboardd. Needs macOS 26.
extern CFTypeRef IOHIDEventCreateWithBytesInternal(CFAllocatorRef,const uint8_t *,CFIndex);
extern CFDataRef IOHIDEventCreateDataInternal(CFAllocatorRef,CFTypeRef);
extern CFArrayRef IOHIDEventGetChildren(CFTypeRef);
extern CFIndex IOHIDEventGetIntegerValue(CFTypeRef,uint32_t);
extern double IOHIDEventGetFloatValue(CFTypeRef,uint32_t);

// Compare everything the reader reports with the contacts still held.
static void check_reader(const struct coral_digitizer_frame *frame, unsigned size, struct coral_sample change)
{
    CFTypeRef event=IOHIDEventCreateWithBytesInternal(NULL,(const uint8_t *)frame,size);
    assert(event);
    bool any=false;
    CFIndex next=0;
    CFArrayRef fingers=IOHIDEventGetChildren(event);
    for (unsigned id=0; id<CORAL_FINGERS; ++id) {
        const struct coral_point *p=&contacts.finger[id];
        any|=p->down;
        if (!p->down && id!=change.id) continue;
        assert(fingers && next<CFArrayGetCount(fingers));
        CFTypeRef finger=CFArrayGetValueAtIndex(fingers,next++);
        assert(IOHIDEventGetFloatValue(finger,0xb0000)==p->x/65536.0);
        assert(IOHIDEventGetFloatValue(finger,0xb0001)==p->y/65536.0);
        assert(IOHIDEventGetIntegerValue(finger,0xb0005)==(CFIndex)id+1); // index
        assert(IOHIDEventGetIntegerValue(finger,0xb0006)==(CFIndex)id+2); // identity
        assert(!!IOHIDEventGetIntegerValue(finger,0xb0009)==p->down);     // touch
    }
    assert(fingers && next==CFArrayGetCount(fingers));
    assert(!!IOHIDEventGetIntegerValue(event,0xb0009)==any);
    assert(IOHIDEventGetFloatValue(event,0xb0000)==change.x/65536.0);
    assert(IOHIDEventGetFloatValue(event,0xb0001)==change.y/65536.0);
    // IOKit writes the parsed event back as the same bytes.
    CFDataRef data=IOHIDEventCreateDataInternal(NULL,event);
    assert(data && CFDataGetLength(data)==(CFIndex)size && !memcmp(CFDataGetBytePtr(data),frame,size));
    CFRelease(data);
    CFRelease(event);
}
#else
#define check_reader(frame,size,change) ((void)0)
#endif

// Every encoded frame goes through the system reader on a Mac.
static unsigned encode(struct coral_digitizer_frame *frame, struct coral_sample change, uint64_t stamp)
{
    unsigned size=coral_digitizer_encode(frame,&contacts,change,stamp,9);
    if (size) check_reader(frame,size,change);
    return size;
}

static struct coral_sample decode(unsigned kind, unsigned id, unsigned tool, unsigned x, unsigned y)
{
    uint8_t event[8]={
        kind, id*16+tool, x&255, ((x>>8)&15)|((y&15)<<4), y>>4, 0xff, 0xff, 0xff,
    };
    return contact_decode(&contacts,event);
}

int main(void)
{
    for (unsigned v=0; v<=5*65536; ++v) {
        union { uint64_t bits; double value; } d={.bits=coral_fixed_double(v)};
        assert(d.value==v/65536.0);
    }
    for (uint32_t cfg=0; cfg<1024; ++cfg) {
        for (uint32_t io=0; io<4; ++io) {
            uint32_t sample=coral_pin_sample(cfg,io);
            assert((sample&15)==(cfg>>2&15));
            assert(((sample>>4)&3)==io);
            assert((sample>>6)==(cfg>>9));
            assert(!!(sample&0x4f)==!!(cfg&0x23c));
        }
    }
    struct coral_digitizer_frame frame;
    _Static_assert(sizeof(struct coral_transducer)==188,"digitizer node");
    _Static_assert(sizeof(frame)==11*188,"ten-finger frame");
    assert(decode(0x33,1,1,0,0).action==CONTACT_NONE);
    assert(decode(0x13,0,0,50,50).action==CONTACT_NONE);
    for (unsigned id=0; id<10; ++id) {
        struct coral_sample a=decode(0x1f,id,id%2+1,0,0);
        assert(a.action==CONTACT_DOWN && a.id==id && !a.x && !a.y);
        assert(encode(&frame,a,22)==(id+2)*188);
        assert(frame.nodes[0].count==id+2 && frame.nodes[0].timestamp==22 && frame.nodes[0].sender==9);
        assert(frame.nodes[0].kind==3 && frame.nodes[0].changes==2);
        assert(frame.nodes[id+1].index==id+1 && frame.nodes[id+1].changes==0x803);
        assert(frame.nodes[0].children==0x803);
        assert(frame.nodes[id+1].tip==0x3ff0000000000000ull && frame.nodes[id+1].depth==1);
        assert(!coral_digitizer_encode(&frame,&contacts,a,0,9));
        assert(!coral_digitizer_encode(&frame,&contacts,a,22,0));
        assert(decode(0x17,id,1,1,1).action==CONTACT_MOVE);
        assert(decode(0x23,id,1,0xfff,0xfff).action==CONTACT_INVALID);
        struct coral_sample b=decode(0x2b,id,1,1439,3039);
        assert(b.action==CONTACT_MOVE && b.x==65535 && b.y==65535);
        assert(encode(&frame,b,23));
        assert(frame.nodes[0].changes==4 && frame.nodes[0].children==0x804);
        assert(frame.nodes[id+1].x==coral_fixed_double(65535) && frame.nodes[id+1].y==coral_fixed_double(65535));
        assert(!coral_digitizer_encode(&frame,&contacts,a,23,9));
    }
    for (unsigned id=0; id<10; ++id) {
        struct coral_sample a=decode(0x3f,id,0,1,1);
        assert(a.action==CONTACT_UP && a.id==id && a.x==65535 && a.y==65535);
        assert(encode(&frame,a,24)==(11-id)*188);
        assert(frame.nodes[1].index==id+1 && !frame.nodes[1].tip);
        assert(frame.nodes[1].changes==0x803);
        assert(frame.nodes[0].flags==(id==9 ? 1u : 0x30001u));
        assert(frame.nodes[0].options==(id==9 ? 0x80011u : 0xb0011u));
        assert(decode(0x33,id,1,0,0).action==CONTACT_NONE);
    }
    // A swipe up retains its origin, an interior finger stays unmarked
    // even when it crosses the bottom strip, and a reused slot starts clean.
    struct coral_sample touch=decode(0x13,0,1,720,2921);
    assert(encode(&frame,touch,25));
    assert(frame.nodes[1].changes==0x803);
    touch=decode(0x23,0,1,720,1600);
    assert(encode(&frame,touch,26));
    assert(frame.nodes[1].changes==0x804 && frame.nodes[0].changes==4);
    touch=decode(0x13,1,1,720,2920);
    assert(encode(&frame,touch,27));
    assert(frame.nodes[1].changes==0x800 && frame.nodes[2].changes==3);
    assert(frame.nodes[0].children==0x803);
    touch=decode(0x33,0,0,0,0);
    assert(encode(&frame,touch,28));
    assert(frame.nodes[1].changes==0x803 && !frame.nodes[2].changes);
    touch=decode(0x23,1,1,720,3039);
    assert(encode(&frame,touch,29));
    assert(frame.nodes[0].children==4 && frame.nodes[1].changes==4);
    assert(decode(0x33,1,0,0,0).action==CONTACT_UP);
    touch=decode(0x13,0,1,720,1500);
    assert(encode(&frame,touch,30));
    assert(frame.nodes[1].changes==3 && frame.nodes[0].children==3);
    touch=decode(0x33,0,0,0,0);
    assert(encode(&frame,touch,31));
    assert(decode(0x23,1,1,5,7).action==CONTACT_DOWN);
    assert(decode(0x23,1,4,5,7).action==CONTACT_UP);
    for (unsigned v=0; v<4096; ++v) {
        struct coral_sample b=decode(0x13,2,1,v,0);
        if (v>1439) assert(b.action==CONTACT_INVALID);
        else assert((b.x*1439u+32767u)/65535u==v);
        b=decode(0x23,2,1,0,v);
        if (v>3039) assert(b.action==CONTACT_INVALID);
        else assert((b.y*3039u+32767u)/65535u==v);
    }
    for (unsigned kind=0; kind<=255; ++kind) {
        for (unsigned flags=0; flags<=255; ++flags) {
            struct coral_sample b=decode(kind,flags>>4,flags&15,60,200);
            if (b.action==CONTACT_NONE || b.action==CONTACT_INVALID) continue;
            assert(b.id<10 && b.x<=65535 && b.y<=65535);
            assert(encode(&frame,b,25));
            assert((kind&0xf3)==0x13 || (kind&0xf3)==0x23 || (kind&0xf3)==0x33);
        }
    }
    puts("PASS ST contacts: 10 slots, 8192 axis values and 65536 event/tool combinations");
}
