// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include "../drivers/coral_contacts.h"
#include "../drivers/coral_digitizer.h"
#include "../drivers/coral_report.h"

static struct coral_contacts contacts;

#ifdef CORAL_IOHID_READBACK
#include <CoreFoundation/CoreFoundation.h>
extern CFTypeRef IOHIDEventCreateWithBytes(CFAllocatorRef,const uint8_t *,CFIndex);
extern CFIndex IOHIDEventGetIntegerValue(CFTypeRef,uint32_t);

// Ask the system parser about the whole hand. Reading the encoder's own
// flags missed a release that kept reporting Touch after the last lift.
static void check_touch(const struct coral_digitizer_frame *frame, bool touching)
{
    CFIndex size=28+frame->count*sizeof(frame->nodes[0]);
    CFTypeRef event=IOHIDEventCreateWithBytes(NULL,(const uint8_t *)frame,size);
    assert(event);
    assert(!!IOHIDEventGetIntegerValue(event,0xb0009)==touching);
    CFRelease(event);
}
#else
#define check_touch(frame,touching) ((void)0)
#endif

static struct coral_sample decode(unsigned kind, unsigned id, unsigned tool, unsigned x, unsigned y)
{
    uint8_t event[8]={
        kind, id*16+tool, x&255, ((x>>8)&15)|((y&15)<<4), y>>4, 0xff, 0xff, 0xff,
    };
    return contact_decode(&contacts,event);
}

int main(void)
{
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
    _Static_assert(sizeof(struct coral_transducer)==104,"digitizer node");
    _Static_assert(sizeof(frame)==1172,"ten-finger frame");
    assert(decode(0x33,1,1,0,0).action==CONTACT_NONE);
    assert(decode(0x13,0,0,50,50).action==CONTACT_NONE);
    for (unsigned id=0; id<10; ++id) {
        struct coral_sample a=decode(0x1f,id,id%2+1,0,0);
        assert(a.action==CONTACT_DOWN && a.id==id && !a.x && !a.y);
        assert(coral_digitizer_encode(&frame,&contacts,a,22,9)==28+(id+2)*104);
        assert(frame.count==id+2 && frame.timestamp==22 && frame.sender==9);
        check_touch(&frame,true);
        assert(frame.nodes[0].kind==3 && frame.nodes[0].changes==2);
        assert(frame.nodes[id+1].index==id+1 && frame.nodes[id+1].changes==0x803);
        assert(frame.nodes[0].children==0x803);
        assert(frame.nodes[id+1].tip==65536 && frame.nodes[id+1].depth==1);
        assert(!coral_digitizer_encode(&frame,&contacts,a,0,9));
        assert(!coral_digitizer_encode(&frame,&contacts,a,22,0));
        assert(decode(0x17,id,1,1,1).action==CONTACT_MOVE);
        assert(decode(0x23,id,1,0xfff,0xfff).action==CONTACT_INVALID);
        struct coral_sample b=decode(0x2b,id,1,1439,3039);
        assert(b.action==CONTACT_MOVE && b.x==65535 && b.y==65535);
        assert(coral_digitizer_encode(&frame,&contacts,b,23,9));
        assert(frame.nodes[0].changes==4 && frame.nodes[0].children==0x804);
        assert(frame.nodes[id+1].x==65535 && frame.nodes[id+1].y==65535);
        assert(!coral_digitizer_encode(&frame,&contacts,a,23,9));
    }
    for (unsigned id=0; id<10; ++id) {
        struct coral_sample a=decode(0x3f,id,0,1,1);
        assert(a.action==CONTACT_UP && a.id==id && a.x==65535 && a.y==65535);
        assert(coral_digitizer_encode(&frame,&contacts,a,24,9)==28+(11-id)*104);
        check_touch(&frame,id!=9);
        assert(frame.nodes[1].index==id+1 && !frame.nodes[1].tip);
        assert(frame.nodes[1].changes==0x803);
        assert(frame.options==(id==9 ? 1u : 0x30001u));
        assert(frame.nodes[0].options==(id==9 ? 0x80011u : 0xb0011u));
        assert(decode(0x33,id,1,0,0).action==CONTACT_NONE);
    }
    // A swipe up retains its origin, an interior finger stays unmarked
    // even when it crosses the bottom strip, and a reused slot starts clean.
    struct coral_sample touch=decode(0x13,0,1,720,2921);
    assert(coral_digitizer_encode(&frame,&contacts,touch,25,9));
    assert(frame.nodes[1].changes==0x803);
    touch=decode(0x23,0,1,720,1600);
    assert(coral_digitizer_encode(&frame,&contacts,touch,26,9));
    assert(frame.nodes[1].changes==0x804 && frame.nodes[0].changes==4);
    check_touch(&frame,true);
    touch=decode(0x13,1,1,720,2920);
    assert(coral_digitizer_encode(&frame,&contacts,touch,27,9));
    assert(frame.nodes[1].changes==0x800 && frame.nodes[2].changes==3);
    assert(frame.nodes[0].children==0x803);
    touch=decode(0x33,0,0,0,0);
    assert(coral_digitizer_encode(&frame,&contacts,touch,28,9));
    assert(frame.nodes[1].changes==0x803 && !frame.nodes[2].changes);
    check_touch(&frame,true);
    touch=decode(0x23,1,1,720,3039);
    assert(coral_digitizer_encode(&frame,&contacts,touch,29,9));
    assert(frame.nodes[0].children==4 && frame.nodes[1].changes==4);
    assert(decode(0x33,1,0,0,0).action==CONTACT_UP);
    touch=decode(0x13,0,1,720,1500);
    assert(coral_digitizer_encode(&frame,&contacts,touch,30,9));
    assert(frame.nodes[1].changes==3 && frame.nodes[0].children==3);
    touch=decode(0x33,0,0,0,0);
    assert(coral_digitizer_encode(&frame,&contacts,touch,31,9));
    check_touch(&frame,false);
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
            assert(coral_digitizer_encode(&frame,&contacts,b,25,9));
            assert((kind&0xf3)==0x13 || (kind&0xf3)==0x23 || (kind&0xf3)==0x33);
        }
    }
    puts("PASS ST contacts: 10 slots, 8192 axis values and 65536 event/tool combinations");
}
