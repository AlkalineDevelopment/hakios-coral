// SPDX-License-Identifier: MIT
// camera_merge.h on frames whose true picture is known: held still, by a hand, with
// something that moves through them, and with another exposure. The noise is that of a
// dark room at the sensor's most gain.
#include <assert.h>
#include <stdio.h>
#include <time.h>
#include "../user/camera_merge.h"

enum { W=1024, H=768, STRIDE=W/4*5+16, BLACK=64, FRAMES=8 };
static uint8_t raw[FRAMES][STRIDE*H],out[STRIDE*H],truth[STRIDE*H];
static uint64_t seed=88172645463325252ull;
static double chance(void) { seed^=seed<<13; seed^=seed>>7; seed^=seed<<17; return (double)(seed>>11)/9007199254740992.0; }
static double bell(void) { return sqrt(-2*log(chance()+1e-12))*cos(6.283185307*chance()); }
static void put(uint8_t *to,int x,int y,double value)
{
    int v=(int)floor(value+0.5);
    uint8_t *p=to+y*STRIDE+x/4*5;
    v=v<0 ? 0 : v>1023 ? 1023 : v;
    p[x&3]=(uint8_t)(v>>2);
    p[4]=(uint8_t)((p[4]&~(3<<(x&3)*2))|(v&3)<<(x&3)*2);
}
static int get(const uint8_t *from,int x,int y) { const uint8_t *p=from+y*STRIDE+x/4*5; return p[x&3]<<2|(p[4]>>(x&3)*2&3); }
// The scene, at any place: slow light, fine lines, hard edges, in the colours of the pixel at X, Y
static double scene(double x,double y,int colour)
{
    double v=60+40*sin(x/170)+30*cos(y/130);
    if (x>600 && y>400) v+=25*sin(x*0.9)*(y>600 ? 1 : 0)+25*sin(y*0.7);
    if (fmod(x+2000,160)<80 && y<300) v*=1.8;
    if (fabs(x-y*0.6-200)<3) v*=0.3;
    return (v<2 ? 2 : v)*(colour==0 ? 0.55 : colour==2 ? 0.4 : 1);
}
static bool inside(double x,double y,double cx,double cy) { return fabs(x-cx)<40 && fabs(y-cy)<40; }
static void shoot(uint8_t *to,double dx,double dy,double mover,double light,bool noisy)
{
    for (int y=0;y<H;y++) for (int x=0;x<W;x++) {
        const int colour=(y&1)+(x&1);
        double v=scene(x+dx,y+dy,colour);
        if (mover>=0 && inside(x+dx,y+dy,300+mover,500)) v=200*(colour==1 ? 1 : 0.5);
        v*=light;
        put(to,x,y,BLACK+v+(noisy ? bell()*sqrt(9+0.9*v) : 0));
    }
}
// Root of the mean square away from the truth, in a part of the picture
static double off(const uint8_t *a,int x0,int y0,int x1,int y1)
{
    double sum=0;
    for (int y=y0;y<y1;y++) for (int x=x0;x<x1;x++) { const double d=get(a,x,y)-get(truth,x,y); sum+=d*d; }
    return sqrt(sum/((x1-x0)*(y1-y0)));
}
static float merged(const double light[FRAMES])
{
    struct coral_merge m;
    assert(coral_merge_begin(&m,raw[0],W,H,STRIDE,0,BLACK));
    printf("  noise taken for %.1f+%.2f v (true: 9.1+0.90 v)\n",m.calm,m.shot);
    assert(m.calm>4 && m.calm<18 && m.shot>0.7 && m.shot<1.25);
    for (int i=1;i<FRAMES;i++) assert(coral_merge_add(&m,raw[i],light ? (float)light[i] : 1));
    const float worth=coral_merge_end(&m,out);
    coral_merge_free(&m);
    return worth;
}
int main(void)
{
    shoot(truth,0,0,-1,1,false);
    puts("held still");
    for (int i=0;i<FRAMES;i++) shoot(raw[i],0,0,-1,1,true);
    double before=off(raw[0],0,0,W,H);
    clock_t t=clock();
    float worth=merged(NULL);
    double after=off(out,0,0,W,H);
    printf("  %.2f before, %.2f after: %.2f times less. Worth %.1f frames, %.0f ms\n",before,after,before/after,worth,(double)(clock()-t)*1000/CLOCKS_PER_SEC);
    assert(before/after>2.3 && worth>6);

    puts("by a hand");
    static const double hand[FRAMES][2]={{0,0},{3.1,-2.2},{6.4,-3.9},{9,-7.3},{14.6,-8.1},{19.2,-12},{22.8,-15.5},{31.3,-20.7}};
    for (int i=0;i<FRAMES;i++) shoot(raw[i],hand[i][0],hand[i][1],-1,1,true);
    worth=merged(NULL);
    after=off(out,40,40,W-40,H-40);
    const double edges=off(out,40,40,600,300),lines=off(out,620,620,W-40,H-40),lines_before=off(raw[0],620,620,W-40,H-40),edges_before=off(raw[0],40,40,600,300);
    printf("  %.2f before, %.2f after: %.2f times less. At the edges %.2f to %.2f, in fine lines %.2f to %.2f. Worth %.1f\n",before,after,before/after,
           edges_before,edges,lines_before,lines,worth);
    assert(before/after>1.7 && edges<edges_before*0.75 && lines<lines_before);

    puts("something moves through it");
    for (int i=0;i<FRAMES;i++) shoot(raw[i],0,0,i*22,1,true);
    shoot(truth,0,0,0,1,false);
    worth=merged(NULL);
    // Where it was first, and the way it went after: there the wall has to be a wall
    const double box=off(out,262,462,338,538),box_before=off(raw[0],262,462,338,538),way=off(out,345,462,520,538),way_before=off(raw[0],345,462,520,538);
    printf("  the thing %.2f to %.2f, its way %.2f to %.2f, all else %.2f. Worth %.1f\n",box_before,box,way_before,way,off(out,0,0,W,440),worth);
    assert(box<box_before*1.05 && way<way_before*0.9);

    puts("with other exposures");
    static const double light[FRAMES]={1,1.1,1.2,0.9,0.8,1.3,1,0.7};
    shoot(truth,0,0,-1,1,false);
    for (int i=0;i<FRAMES;i++) shoot(raw[i],0,0,-1,light[i],true);
    worth=merged(light);
    after=off(out,0,0,W,H);
    double mean=0;
    for (int y=0;y<H;y++) for (int x=0;x<W;x++) mean+=get(out,x,y)-get(truth,x,y);
    printf("  %.2f times less, %.2f too bright. Worth %.1f\n",before/after,mean/(W*H),worth);
    assert(before/after>2 && fabs(mean/(W*H))<0.5);

    puts("with pixels that shine by themselves");
    static const int dots[4][2]={{100,650},{333,701},{512,512},{801,333}};
    for (int i=0;i<FRAMES;i++) {
        shoot(raw[i],0,0,-1,1,true);
        for (int d=0;d<4;d++) put(raw[i],dots[d][0],dots[d][1],700);
    }
    (void)merged(NULL);
    for (int d=0;d<4;d++) {
        const int x=dots[d][0],y=dots[d][1];
        printf("  %d,%d: %d for %d\n",x,y,get(out,x,y),get(truth,x,y));
        assert(abs(get(out,x,y)-get(truth,x,y))<40);
    }
    after=off(out,0,0,W,H);
    assert(before/after>2.3);

    struct coral_merge m;
    assert(!coral_merge_begin(&m,raw[0],100,100,125,0,BLACK) && coral_merge_begin(&m,raw[0],W,H,STRIDE,0,BLACK) && !coral_merge_add(&m,raw[1],3));
    // One frame alone comes out as it went in
    memset(out,0,sizeof(out));
    (void)coral_merge_end(&m,out);
    for (int y=0;y<H;y++) assert(!memcmp(out+y*STRIDE,raw[0]+y*STRIDE,W/4*5));
    coral_merge_free(&m);
    puts("MERGE PASS");
}
