// SPDX-License-Identifier: MIT
// The autofocus on a made-up lens and sensor: texture blurred by how far the lens is off,
// with the noise of a dark room, the lens a frame late, as coral_camera.c moves it.
#include <stdio.h>
#include <stdlib.h>
#include "../user/camera_focus.h"

enum { W=512, H=384, STRIDE=640 };
static uint8_t raw[STRIDE*H];
static float scene[H][W],blurred[H][W],tmp[H][W];
static uint64_t seed=1;
static double chance(void) { seed=seed*6364136223846793005ull+1442695040888963407ull; return (double)(seed>>33)/(double)(1ull<<31); }
static double normal(void) { double s=-6; for (int i=0;i<12;i++) s+=chance(); return s; }
static void put(uint32_t x,uint32_t y,int v)
{
    uint8_t *g=raw+(size_t)y*STRIDE+x/4*5;
    v=v<0 ? 0 : v>1023 ? 1023 : v;
    g[x%4]=(uint8_t)(v>>2);
    g[4]=(uint8_t)((g[4]&~(3u<<x%4*2))|(unsigned)(v&3)<<x%4*2);
}
static void texture(float contrast)
{
    static float big[H/4+2][W/4+2];
    for (int y=0;y<H/4+2;y++) for (int x=0;x<W/4+2;x++) big[y][x]=(float)normal();
    for (int y=0;y<H;y++) for (int x=0;x<W;x++) {
        float fx=(float)(x%4)/4,fy=(float)(y%4)/4; int i=x/4,j=y/4;
        float v=(big[j][i]*(1-fx)+big[j][i+1]*fx)*(1-fy)+(big[j+1][i]*(1-fx)+big[j+1][i+1]*fx)*fy;
        scene[y][x]=1+contrast*(v+0.5f*(float)normal());
    }
}
// A box of any width, its two outer pixels counted in part
static void blur(float r)
{
    const int whole=(int)r;
    const float part=r-whole;
    for (int pass=0;pass<2;pass++) {
        const float (*from)[W]=pass ? (const float (*)[W])tmp : (const float (*)[W])scene; float (*to)[W]=pass ? blurred : tmp;
        for (int y=0;y<H;y++) for (int x=0;x<W;x++) {
            float s=0,n=0;
            for (int k=-whole-1;k<=whole+1;k++) {
                int i=pass ? x : x+k,j=pass ? y+k : y;
                float w=abs(k)>whole ? part : 1;
                if (i>=0 && i<W && j>=0 && j<H) { s+=w*from[j][i]; n+=w; }
            }
            to[y][x]=s/n;
        }
    }
}
static float blurred_for=-1;
static void take(int lens,int sharp,double light,double noise)
{
    float r=abs(lens-sharp)/24.0f;
    if (r>14) r=14;
    if (r!=blurred_for) { blur(r); blurred_for=r; }
    for (uint32_t y=0;y<H;y++) for (uint32_t x=0;x<W;x++) {
        double v=blurred[y][x]*light;
        put(x,y,(int)(64+v+normal()*sqrt(noise*(v>0 ? v : 0)+noise*noise)+0.5));
    }
}
#define NEED(x) do { if (!(x)) { printf("line %d: %s\n",__LINE__,#x); return 1; } } while (0)
static const float middle[4]={0.2f,0.2f,0.8f,0.8f};
struct run { struct coral_focus f; int lens,next,last; unsigned frame; };
// Frames until it watches again. The light needs a few to settle, as after a start.
static int go(struct run *r,int sharp,double light,double noise,unsigned frames,bool asked,int dark)
{
    int done=-1;
    for (unsigned i=0;i<frames;i++) {
        double now=(int)i<dark ? light/(double)(1<<((dark-(int)i)/2+1)) : light;
        take((r->lens*2+r->last)/3,sharp,now,noise);        // It moved while the frame was taken
        struct focus_view v={.d=coral_focus_measure(raw,W,H,STRIDE,0,middle),.at=r->lens,.settled=(int)i>=dark,.asked=asked && !i,.seconds=0.033f};
        int to=coral_focus_frame(&r->f,&v);
        r->last=r->lens;
        r->lens=r->next;                                    // What was asked a frame ago is there with the next one
        if (to!=FOCUS_STAY) r->next=to;
        if (r->f.state==FOCUS_WATCH && done<0) done=(int)i;
    }
    return done;
}
int main(void)
{
    // Each order of colours, no noise: green is found, and a sharper picture has more.
    texture(0.2f);
    for (uint32_t b=0;b<4;b++) {
        blurred_for=-1; blur(0);
        for (uint32_t y=0;y<H;y++) for (uint32_t x=0;x<W;x++) { uint32_t site=(y&1)*2+(x&1); put(x,y,site==b || site==3-b ? 1000 : 64+200); }
        struct focus_detail d=coral_focus_measure(raw,W,H,STRIDE,b,middle);
        NEED(fabsf(d.level-200)<0.01f && d.coarse==0 && d.fine==0);
    }
    // Noise alone is nothing to focus on.
    for (int y=0;y<H;y++) for (int x=0;x<W;x++) scene[y][x]=1;
    blurred_for=-1; take(500,500,40,1);
    struct focus_detail flat=coral_focus_measure(raw,W,H,STRIDE,0,middle);
    texture(0.2f); blurred_for=-1; take(500,500,40,1);
    struct focus_detail real=coral_focus_measure(raw,W,H,STRIDE,0,middle);
    NEED(focus_together(&real)>20*fabsf(focus_together(&flat)));
    // Sharp far, in the middle and near, in daylight, in a room and in the dark
    static const struct { double light,noise; float contrast; int off; } rooms[]={{200,0.1,0.15f,20},{60,0.5,0.12f,24},{35,1,0.12f,26},{20,1,0.18f,40}};   // 24 is one pixel of blur
    int most=0;
    for (unsigned k=0;k<sizeof(rooms)/sizeof(*rooms);k++) for (int sharp=60;sharp<1000;sharp+=230) for (int from=0;from<=1023;from+=511) {
        texture(rooms[k].contrast); blurred_for=-1;
        struct run r={.lens=from,.next=from,.last=from};
        int done=go(&r,sharp,rooms[k].light,rooms[k].noise,120,false,8);
        if (done<0 || abs(r.lens-sharp)>rooms[k].off) { printf("room %u sharp at %d from %d: at %d after %d\n",k,sharp,from,r.lens,done); return 1; }
        if (done>most) most=done;
        // And there it stays.
        NEED(r.f.runs==1);
    }
    printf("in focus after %d frames at most\n",most);
    // A shadow's edge across the picture that is there at any focus
    texture(0.1f);
    for (int y=0;y<H;y++) for (int x=0;x<W;x++) scene[y][x]*=x<W/2-20 ? 1.6f : x>W/2+20 ? 0.4f : 1.6f-1.2f*(float)(x-W/2+20)/40;
    blurred_for=-1;
    struct run s={.lens=100,.next=100,.last=100};
    NEED(go(&s,620,60,0.5,150,false,8)>0 && abs(s.lens-620)<=20 && s.f.runs==1);
    // Half a minute of the same: not one more run. Then something nearer: one more, and there.
    texture(0.12f); blurred_for=-1;
    struct run r={.lens=300,.next=300,.last=300};
    NEED(go(&r,400,40,1,900,false,8)>0 && r.f.runs==1 && abs(r.lens-400)<=30);
    go(&r,850,40,1,200,false,0);
    NEED(r.f.runs==2 && abs(r.lens-850)<=30);
    // A tap: again, at once
    go(&r,850,40,1,100,true,0);
    NEED(r.f.runs==3 && abs(r.lens-850)<=30);
    // A white wall: it says so, rests, and does not go on looking.
    for (int y=0;y<H;y++) for (int x=0;x<W;x++) scene[y][x]=1;
    blurred_for=-1;
    struct run w={.lens=300,.next=300,.last=300};
    go(&w,500,100,1,600,false,8);
    NEED(!w.f.found && w.f.runs==1 && w.f.state==FOCUS_WATCH);
    puts("FOCUS PASS");
    return 0;
}
