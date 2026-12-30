// SPDX-License-Identifier: MIT
// Autofocus by contrast for the rear lenses (user/camera.patch uses it). Two things make
// it hold still: the sensor's noise is taken out of the measure, and one run over the
// lens's way decides, once the light has settled. tests/focus.c.
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// ---- how sharp a part of the picture is ------------------------------------------------
// Steps between blocks of 8 and of 4 pixels over the light, the light, and how far noise may put the steps off
struct focus_detail { float coarse,fine,level,doubt; };
static inline int focus_pixel(const uint8_t *line,uint32_t x)
{
    const uint8_t *g=line+x/4*5;
    return (g[x&3]<<2|(g[4]>>((x&3)*2)&3))-64;
}
// Each block's green is measured twice, on the even lines and on the odd ones. Both see the
// same thing, so what they differ by is noise, and as much of it is in the steps.
static inline float focus_scale(const uint8_t *raw,uint32_t stride,uint32_t bayer,uint32_t cx,uint32_t cy,uint32_t cw,uint32_t ch,uint32_t block,float *level,float *doubt)
{
    enum { MOST=512 };
    static __thread float above[MOST],here[MOST];
    uint32_t wide=cw/block,high=ch/block,n=0,rows=0;
    const uint32_t even_green=bayer==0 || bayer==3,odd_green=!even_green;       // Where green is in the even and the odd lines
    double steps=0,light=0,odd=0,odd2=0;
    if (wide>MOST) wide=MOST;
    if (wide<2 || high<2) { *level=0; return 0; }
    for (uint32_t j=0;j<high;j++) {
        for (uint32_t i=0;i<wide;i++) {
            int a=0,b=0;
            for (uint32_t y=0;y<block;y++) {
                const uint8_t *even=raw+(size_t)(cy+j*block+y)*2*stride,*next=even+stride;
                for (uint32_t x=0;x<block;x++) {
                    uint32_t at=(cx+i*block+x)*2;
                    a+=focus_pixel(even,at+even_green);
                    b+=focus_pixel(next,at+odd_green);
                }
            }
            float d=(float)(a-b)/(block*block),v=(float)(a+b)/(2*block*block);
            here[i]=v;
            light+=v; odd+=d; odd2+=(double)d*d; n++;
            if (i) steps+=(here[i]-here[i-1])*(here[i]-here[i-1]);
            if (rows) steps+=(v-above[i])*(v-above[i]);
        }
        memcpy(above,here,sizeof(float)*wide);
        rows++;
    }
    light/=n; odd/=n; odd2=odd2/n-odd*odd;
    *level=(float)light;
    double left=steps/n-odd2;
    if (light>1) *doubt+=(float)(odd2/(light*light)*sqrt(6.0/n));
    return light>1 && left>0 ? (float)(left/(light*light)) : 0;
}
// WINDOW: left, top, right, bottom as parts of the picture
static inline struct focus_detail coral_focus_measure(const uint8_t *raw,uint32_t width,uint32_t height,uint32_t stride,uint32_t bayer,const float window[4])
{
    struct focus_detail d={0};
    float unused;
    uint32_t w=width/2,h=height/2,x0=(uint32_t)(window[0]*w),y0=(uint32_t)(window[1]*h),x1=(uint32_t)(window[2]*w),y1=(uint32_t)(window[3]*h);
    if (x1>w) x1=w;
    if (y1>h) y1=h;
    if (x0+16>x1 || y0+16>y1) { x0=y0=0; x1=w; y1=h; }
    d.coarse=focus_scale(raw,stride,bayer,x0,y0,x1-x0,y1-y0,4,&d.level,&d.doubt);
    // The fine one from the middle quarter of it, for the same work
    d.fine=focus_scale(raw,stride,bayer,x0+(x1-x0)/4,y0+(y1-y0)/4,(x1-x0)/2,(y1-y0)/2,2,&unused,&d.doubt);
    return d;
}

// ---- where the lens goes ---------------------------------------------------------------
enum { FOCUS_FAR=0, FOCUS_NEAR=1023, FOCUS_STEP=64, FOCUS_NEARBY=20, FOCUS_STAY=-1, FOCUS_POINTS=FOCUS_NEAR/FOCUS_STEP+2 };
enum focus_state { FOCUS_NEW, FOCUS_WATCH, FOCUS_CALM, FOCUS_TO_END, FOCUS_RUN, FOCUS_CHECK, FOCUS_ARRIVE };
struct coral_focus {
    enum focus_state state;
    bool known,found;                               // A lens position is known, and there was something to see
    int at,target;                                  // Where the lens is and where it is sent
    int way,points,worse,best;
    struct { int at; float v; } point[FOCUS_POINTS];
    int check,middle,further;
    bool back;
    float checked[3];
    unsigned waited,calm,unlike,runs,frames;
    float floor,reference,light,last,last_light;
};
struct focus_view {
    struct focus_detail d;
    int at;                                         // Where the lens was for this frame
    bool settled;                                   // The exposure is as it should be
    bool asked,locked;                              // iOS wants it now, or wants it left alone
    float seconds;                                  // From one frame to the next
};
static inline float focus_together(const struct focus_detail *d) { return d->coarse+d->fine; }
// The top of the parabola through three points
static inline int focus_top(int a,float va,int b,float vb,int c,float vc)
{
    float p=(float)(b-a),q=(float)(b-c),under=p*(vb-vc)-q*(vb-va);
    if (fabsf(under)<1e-12f) return b;
    float top=b-0.5f*(p*p*(vb-vc)-q*q*(vb-va))/under;
    return top<(float)(a<c ? a : c) ? (a<c ? a : c) : top>(float)(a>c ? a : c) ? (a>c ? a : c) : (int)(top+0.5f);
}
static inline int focus_send(struct coral_focus *f,int to)
{
    f->target=to<FOCUS_FAR ? FOCUS_FAR : to>FOCUS_NEAR ? FOCUS_NEAR : to;
    f->waited=0;
    return f->target;
}
static inline int focus_begin(struct coral_focus *f)
{
    // From the end that is closer, in long steps: that way is not measured.
    f->way=f->at<(FOCUS_FAR+FOCUS_NEAR)/2 ? 1 : -1;
    f->points=f->worse=f->best=0;
    f->runs++;
    f->state=FOCUS_TO_END;
    return focus_send(f,f->way>0 ? FOCUS_FAR : FOCUS_NEAR);
}
// One frame has come. Where the lens is to go now, or FOCUS_STAY.
static inline int coral_focus_frame(struct coral_focus *f,const struct focus_view *v)
{
    const float now=focus_together(&v->d),light=v->d.level;
    f->frames++;
    f->at=v->at;
    if (!f->known) { f->known=true; f->target=v->at; }
    const bool there=v->at==f->target;
    if (v->asked && f->state!=FOCUS_TO_END && f->state!=FOCUS_RUN) { f->state=FOCUS_NEW; f->waited=0; }
    // A command that got lost is sent again.
    if (!there && ++f->waited>8 && f->state!=FOCUS_NEW) return focus_send(f,f->target);
    switch (f->state) {
    case FOCUS_NEW:
        // Not before the light is right, but not for ever either.
        if (!v->settled && ++f->waited*v->seconds<1.0f) return FOCUS_STAY;
        return focus_begin(f);
    case FOCUS_TO_END:
        if (!there) return FOCUS_STAY;
        f->state=FOCUS_RUN;
        return FOCUS_STAY;                          // The lens came to rest while this frame was taken
    case FOCUS_RUN: {
        // The lens goes on with every frame, and each frame says itself where it was.
        const bool more=f->way>0 ? f->target<FOCUS_NEAR : f->target>FOCUS_FAR;
        if (!f->points || v->at!=f->point[f->points-1].at) {
            if (f->points==FOCUS_POINTS) f->points--;
            f->point[f->points].at=v->at;
            f->point[f->points].v=now;
            if (now>f->point[f->best].v) f->best=f->points;
            f->points++;
            // Shadows and lamps have steps that no lens takes away: what counts is above the least of all.
            f->floor=f->point[0].v;
            for (int i=1;i<f->points;i++) if (f->point[i].v<f->floor) f->floor=f->point[i].v;
            f->worse=now<f->floor+(f->point[f->best].v-f->floor)*0.6f ? f->worse+1 : 0;
        }
        const bool end=f->way>0 ? v->at>=FOCUS_NEAR : v->at<=FOCUS_FAR;
        const float top=f->point[f->best].v,clear=top-f->floor-5*v->d.doubt;
        // Past it, and it stood out: the rest of the way is not needed.
        if (!end && !(f->worse>=3 && clear>0 && top>1.5f*f->floor)) return more ? focus_send(f,f->target+f->way*FOCUS_STEP) : FOCUS_STAY;
        f->found=clear>0 && top>1.1f*f->floor;
        // Nothing to see, a white wall: a place where most of a room is sharp
        if (!f->found) { f->state=FOCUS_ARRIVE; f->calm=0; return focus_send(f,FOCUS_NEAR/4); }
        int b=f->best;
        f->middle=b>0 && b+1<f->points ? focus_top(f->point[b-1].at,f->point[b-1].v,f->point[b].at,f->point[b].v,f->point[b+1].at,f->point[b+1].v) : f->point[b].at;
        if (f->middle<FOCUS_FAR+FOCUS_NEARBY) f->middle=FOCUS_FAR+FOCUS_NEARBY;
        if (f->middle>FOCUS_NEAR-FOCUS_NEARBY) f->middle=FOCUS_NEAR-FOCUS_NEARBY;
        f->check=f->further=0;
        f->calm=0;
        f->state=FOCUS_CHECK;
        return focus_send(f,f->middle-FOCUS_NEARBY);
    }
    case FOCUS_CHECK: {
        // Three places close together with the lens at rest: the one frame it moved in is let go.
        if (!there) return FOCUS_STAY;
        if (!f->calm++) return FOCUS_STAY;
        float *t=f->checked;
        t[f->check++]=now;
        f->calm=0;
        if (f->back) { f->back=false; f->check=3; }
        if (f->check<3) return focus_send(f,f->middle+(f->check-1)*FOCUS_NEARBY);
        // The best at one side: on that way, until it is less again.
        const int side=t[2]>t[1] && t[2]>=t[0] ? 1 : t[0]>t[1] ? -1 : 0,beyond=f->middle+side*2*FOCUS_NEARBY;
        if (side && f->further<5 && beyond>=FOCUS_FAR && beyond<=FOCUS_NEAR) {
            f->further++;
            f->middle+=side*FOCUS_NEARBY;
            if (side>0) { t[0]=t[1]; t[1]=t[2]; f->check=2; return focus_send(f,beyond); }
            // Backwards the new one goes to the front.
            t[2]=t[1]; t[1]=t[0]; f->check=0;
            f->back=true;
            return focus_send(f,beyond);
        }
        const int a=f->middle-FOCUS_NEARBY,c=f->middle+FOCUS_NEARBY;
        f->state=FOCUS_ARRIVE;
        return focus_send(f,side>0 ? c : side<0 ? a : focus_top(a,t[0],f->middle,t[1],c,t[2]));
    }
    case FOCUS_ARRIVE:
        if (!there || f->calm++<2) return FOCUS_STAY;
        f->reference=now;
        f->light=light;
        f->unlike=0;
        f->state=FOCUS_WATCH;
        return FOCUS_STAY;
    case FOCUS_WATCH: {
        // Another picture than the one it was focused for, for two thirds of a second
        const bool same=f->found ? now>f->floor+(f->reference-f->floor)*0.5f-4*v->d.doubt && now<f->reference*2.5f+4*v->d.doubt : now<f->reference*3+12*v->d.doubt;
        const bool lit=light>f->light*0.6f && light<f->light*1.7f;
        if (v->locked || (same && lit)) { f->unlike=0; return FOCUS_STAY; }
        if (++f->unlike*v->seconds<0.66f) return FOCUS_STAY;
        f->state=FOCUS_CALM;
        f->calm=0;
        f->waited=0;
        f->last=now;
        f->last_light=light;
        return FOCUS_STAY;
    }
    case FOCUS_CALM: {
        // And then the phone is held still, or a second and a half has gone by.
        const bool still=fabsf(now-f->last)<0.3f*f->last+4*v->d.doubt && fabsf(light-f->last_light)<0.12f*f->last_light+1;
        f->calm=still ? f->calm+1 : 0;
        f->last=now;
        f->last_light=light;
        if ((f->calm*v->seconds<0.2f || !v->settled) && ++f->waited*v->seconds<1.5f) return FOCUS_STAY;
        return focus_begin(f);
    }
    }
    return FOCUS_STAY;
}
