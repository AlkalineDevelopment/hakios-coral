// SPDX-License-Identifier: MIT
// Pictures come back as they were, and the finger of the lab cable goes where it is sent.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../drivers/coral_digitizer.h"
#include "../drivers/coral_hands.h"
#include "../tools/phone_picture.h"

static void picture(uint32_t wide,uint32_t high,uint32_t (*ink)(uint32_t x,uint32_t y),uint32_t most)
{
    uint32_t room=hands_room(wide,high),*in=malloc(wide*high*4),*out=malloc(wide*high*4);
    uint8_t *packed=malloc(room);
    for (uint32_t y=0;y<high;y++) for (uint32_t x=0;x<wide;x++) in[y*wide+x]=ink(x,y);
    uint32_t n=hands_pack(packed,in,wide,high);
    assert(n<=room && (!most || n<=most) && picture_unpack(packed,n,out,wide,high));
    for (uint32_t i=0;i<wide*high;i++) assert(out[i]==(in[i]|0xff000000u));
    // A picture that lost its end or a byte is not taken for one.
    assert(!picture_unpack(packed,n-1,out,wide,high) && !picture_unpack(packed,n,out,wide+1,high));
    free(in); free(out); free(packed);
}
static uint32_t flat(uint32_t x,uint32_t y) { (void)x; (void)y; return 0x00ffffff; }
static uint32_t dark(uint32_t x,uint32_t y) { (void)x; (void)y; return 0xff000000; }
static uint32_t slope(uint32_t x,uint32_t y) { return (x&255)<<16|(y&255)<<8|((x+y)&255); }
static uint32_t noise(uint32_t x,uint32_t y) { uint32_t v=(x*2654435761u)^(y*40503u*65537u); return v^v>>13; }
static uint32_t list(uint32_t x,uint32_t y) { return y%60==0 ? 0xc6c6c8 : x>40 && x<200 && (x*7+y*13)%11<4 ? 0x111111 : 0xf2f2f7; }

static struct coral_contacts state;
static struct coral_hand hand;
// Follows one gesture, a look every 4 ms, and gives the encoder each change.
static unsigned follow(uint64_t from,unsigned *moves,uint64_t *took)
{
    unsigned downs=0,ups=0,x=0,y=0;
    *moves=0;
    for (uint64_t t=0;hands_busy(&hand);t+=4) {
        assert(t<11000);
        struct coral_sample s=hands_step(&hand,&state,from+t);
        if (s.action==CONTACT_NONE) continue;
        struct coral_digitizer_frame frame;
        assert(coral_digitizer_encode(&frame,&state,s,1+t,7));
        if (s.action==CONTACT_DOWN) { downs++; assert(s.x==hand.from[0] && s.y==hand.from[1]); }
        if (s.action==CONTACT_MOVE) { (*moves)++; assert(downs==1 && !ups); }
        if (s.action==CONTACT_UP) { ups++; assert(s.x==hand.to[0] && s.y==hand.to[1]); *took=t; }
        x=s.x; y=s.y;
    }
    assert(downs==1 && ups==1 && !state.finger[HANDS_FINGER].down);
    (void)x; (void)y;
    return downs;
}
static void send(unsigned a,unsigned b,unsigned c,unsigned d)
{
    hand.from[0]=(uint16_t)a; hand.from[1]=(uint16_t)b; hand.to[0]=(uint16_t)c; hand.to[1]=(uint16_t)d;
}

int main(void)
{
    picture(720,1520,flat,40000);
    picture(720,1520,dark,40000);
    picture(720,1520,slope,0);
    picture(720,1520,noise,0);
    picture(720,1520,list,0);
    picture(1,1,noise,0);
    picture(63,1,flat,0);

    // Who touched last: a person for 5 s, the Mac for 30, and a person's touch shows in between.
    assert(hands_sign(100000,0,0)==HANDS_NOBODY && hands_sign(100000,99000,0)==HANDS_PERSON && hands_sign(100000,95000,0)==HANDS_NOBODY);
    assert(hands_sign(100000,0,71000)==HANDS_MAC && hands_sign(100000,0,70000)==HANDS_NOBODY);
    assert(hands_sign(100000,99000,98000)==HANDS_PERSON && hands_sign(100000,98000,99000)==HANDS_MAC);
    assert(hands_sign(100000,94000,80000)==HANDS_MAC);
    assert(hands_quiet(9000,0)==HANDS_NEVER && hands_quiet(9000,8000)==1000 && hands_quiet(9000000,1)==HANDS_NEVER);

    unsigned moves;
    uint64_t took=0;
    // Nothing asked, nothing done.
    assert(hands_step(&hand,&state,5).action==CONTACT_NONE);
    // A tap stays where it is.
    send(30000,30000,30000,30000);
    assert(hands_ask(&hand,0,60) && !hands_ask(&hand,0,60));
    follow(1000,&moves,&took);
    assert(!moves && took>=60 && took<=68);
    // A swipe up from the lower edge, which iOS has to know as one from the edge.
    send(32768,65000,32768,20000);
    assert(hands_ask(&hand,200,0));
    follow(5000,&moves,&took);
    assert(moves>40 && took>=200 && took<=212 && state.finger[HANDS_FINGER].edge);
    // A slow drag that rests at its end does not throw the page.
    send(100*655,40000,10*655,30000);
    assert(hands_ask(&hand,400,150));
    follow(9000,&moves,&took);
    assert(took>=550 && took<=562);
    send(30000,30000,31000,30000);
    assert(hands_ask(&hand,100,0));
    follow(20000,&moves,&took);
    assert(!state.finger[HANDS_FINGER].edge);
    // Too short, too long, or while a tenth real finger is there.
    assert(!hands_ask(&hand,0,5) && !hands_ask(&hand,HANDS_LONGEST,1) && !hands_ask(&hand,~0u,1) && !hands_ask(&hand,1,~0u));
    state.finger[HANDS_FINGER].down=true;
    assert(hands_ask(&hand,0,60) && hands_step(&hand,&state,30000).action==CONTACT_NONE);
    state.finger[HANDS_FINGER].down=false;
    follow(31000,&moves,&took);
    puts("HANDS PASS");
}
