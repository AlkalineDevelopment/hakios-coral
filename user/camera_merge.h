// SPDX-License-Identifier: MIT
// Several raw frames of a camera become one with less noise (user/camera.patch uses it for
// photographs). The first frame is the picture. Each one after it is laid over it piece by
// piece, as the hand has moved in between, and counts wherever it shows the same thing: how
// far two frames may differ by noise alone is measured in the first one itself. What has
// moved stays as the first frame has it. All of it before there are colours. tests/merge.c.
//
// In quads of 2x2 pixels, so that every pixel stays with its colour.
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
#if defined(__APPLE__) && !defined(MERGE_ALONE)
#include <dispatch/dispatch.h>
#define MERGE_TOGETHER 1
#else
#define MERGE_TOGETHER 0
#endif

enum { MERGE_BANDS=6, MERGE_LAYERS=4, MERGE_TILE=32 /* quads */, MERGE_FAR=6 /* steps of the coarsest layer, 16 pixels each */ };
struct merge_layer { int w,h; int16_t *v; };
struct merge_frame { uint16_t *pixel; struct merge_layer layer[MERGE_LAYERS]; };        // Layer 0: the sum of each quad
struct coral_merge {
    int width,height,stride,bayer,black;
    struct merge_frame first,next;
    float *sum,*weight,*far,*row;       // Per pixel, per quad, per quad, and room for lines, for each band
    int16_t *shift;                     // Two numbers a tile
    float calm,shot;                    // A pixel's variance at the light v: calm+shot*v
    unsigned frames;
    bool ready;
};

// Work that goes line by line, in a few bands at a time. Each line is written by one of them alone,
// so what comes out does not depend on how many there are.
struct merge_band { struct coral_merge *m; void *with; void (*work)(struct coral_merge *m,void *with,int from,int to,int band); int lines,step,bands; };
static inline void merge_one_band(void *context,size_t i)
{
    const struct merge_band *b=context;
    const int parts=(b->lines+b->step-1)/b->step,from=parts*(int)i/b->bands*b->step,to=parts*((int)i+1)/b->bands*b->step;
    if (from<to) b->work(b->m,b->with,from,to<b->lines ? to : b->lines,(int)i);
}
static inline void merge_all(struct coral_merge *m,void *with,int lines,int step,void (*work)(struct coral_merge *m,void *with,int from,int to,int band))
{
    struct merge_band b={m,with,work,lines,step,MERGE_BANDS};
#if MERGE_TOGETHER
    dispatch_apply_f(MERGE_BANDS,DISPATCH_APPLY_AUTO,&b,merge_one_band);
#else
    for (size_t i=0;i<MERGE_BANDS;i++) merge_one_band(&b,i);
#endif
}

static inline void merge_frame_free(struct merge_frame *f)
{
    free(f->pixel);
    for (int i=0;i<MERGE_LAYERS;i++) free(f->layer[i].v);
    memset(f,0,sizeof(*f));
}
static inline void coral_merge_free(struct coral_merge *m)
{
    merge_frame_free(&m->first);
    merge_frame_free(&m->next);
    free(m->sum); free(m->weight); free(m->far); free(m->row); free(m->shift);
    memset(m,0,sizeof(*m));
}
static inline bool merge_frame_room(struct merge_frame *f,int width,int height)
{
    bool ok=(f->pixel=malloc((size_t)width*(size_t)height*2))!=NULL;
    for (int i=0,w=width/2,h=height/2;i<MERGE_LAYERS;i++,w/=2,h/=2) {
        f->layer[i]=(struct merge_layer){w,h,malloc((size_t)w*(size_t)h*2)};
        ok=ok && f->layer[i].v;
    }
    return ok;
}
// Ten bits a pixel, four in five bytes. SCALE: as if it had been exposed as the first one was
struct merge_source { struct merge_frame *f; const uint8_t *raw; float scale; int layer; };
static inline void merge_unpack_lines(struct coral_merge *m,void *with,int from,int to,int band)
{
    const struct merge_source *source=with;
    struct merge_frame *f=source->f;
    const uint8_t *raw=source->raw;
    const float scale=source->scale;
    const int w=m->width,black=m->black;
    (void)band;
    for (int y=from;y<to;y++) {
        const uint8_t *in=raw+(size_t)y*(size_t)m->stride;
        uint16_t *out=f->pixel+(size_t)y*(size_t)w;
        int x=0;
#ifdef __ARM_NEON
        // Eight pixels at a time. Sixteen bytes are read for ten, so the last few are left to the plain way
        static const uint8_t high_at[16]={0,255,1,255,2,255,3,255,5,255,6,255,7,255,8,255},low_at[16]={4,255,4,255,4,255,4,255,9,255,9,255,9,255,9,255};
        static const int16_t down[8]={0,-2,-4,-6,0,-2,-4,-6};
        const uint8x16_t high_from=vld1q_u8(high_at),low_from=vld1q_u8(low_at);
        const int16x8_t by=vld1q_s16(down);
        for (;x+4<=w/4;x+=2,in+=10,out+=8) {
            const uint8x16_t bytes=vld1q_u8(in);
            const uint16x8_t high=vreinterpretq_u16_u8(vqtbl1q_u8(bytes,high_from)),low=vshlq_u16(vreinterpretq_u16_u8(vqtbl1q_u8(bytes,low_from)),by);
            vst1q_u16(out,vorrq_u16(vshlq_n_u16(high,2),vandq_u16(low,vdupq_n_u16(3))));
        }
#endif
        for (;x<w/4;x++,in+=5,out+=4) {
            const unsigned low=in[4];
            out[0]=(uint16_t)(in[0]<<2|(low&3));
            out[1]=(uint16_t)(in[1]<<2|(low>>2&3));
            out[2]=(uint16_t)(in[2]<<2|(low>>4&3));
            out[3]=(uint16_t)(in[3]<<2|low>>6);
        }
        if (scale!=1) {
            out=f->pixel+(size_t)y*(size_t)w;
            for (int x=0;x<w;x++) {
                float v=((float)out[x]-(float)black)*scale+(float)black+0.5f;
                out[x]=(uint16_t)(v<0 ? 0 : v>4000 ? 4000 : v);
            }
        }
    }
    struct merge_layer *l=f->layer;
    for (int y=from/2;y<to/2;y++) {
        const uint16_t *a=f->pixel+(size_t)(2*y)*(size_t)w,*b=a+w;
        int16_t *out=l->v+(size_t)y*(size_t)l->w;
        for (int x=0;x<l->w;x++) out[x]=(int16_t)(a[2*x]+a[2*x+1]+b[2*x]+b[2*x+1]-4*black);
    }
}
static inline void merge_halve_lines(struct coral_merge *m,void *with,int from,int to,int band)
{
    const struct merge_source *source=with;
    const struct merge_layer *big=source->f->layer+source->layer-1,*l=big+1;
    (void)m;
    (void)band;
    for (int y=from;y<to;y++) {
        const int16_t *a=big->v+(size_t)(2*y)*(size_t)big->w,*b=a+big->w;
        int16_t *out=l->v+(size_t)y*(size_t)l->w;
        for (int x=0;x<l->w;x++) out[x]=(int16_t)((a[2*x]+a[2*x+1]+b[2*x]+b[2*x+1]+2)>>2);
    }
}
static inline void merge_unpack(struct coral_merge *m,struct merge_frame *f,const uint8_t *raw,float scale)
{
    struct merge_source source={f,raw,scale,1};
    merge_all(m,&source,m->height,2,merge_unpack_lines);
    for (;source.layer<MERGE_LAYERS;source.layer++) merge_all(m,&source,f->layer[source.layer].h,1,merge_halve_lines);
}

// The two greens of a quad see the same light. What they differ by is noise and, where there
// are edges, a little of those: at each light the calmer tiles of the picture tell.
enum { MERGE_NOISE_TILE=16 };           // Quads
static inline void merge_noise_lines(struct coral_merge *m,void *with,int from,int to,int band)
{
    enum { TILE=MERGE_NOISE_TILE };
    const int across=m->width/2/TILE,diagonal=m->bayer==0 || m->bayer==3;
    float *all=with;
    (void)band;
    for (int j=from;j<to;j++) for (int i=0;i<across;i++) {
        int light=0,d=0;
        int64_t d2=0;
        for (int y=0;y<TILE;y++) {
            const uint16_t *a=m->first.pixel+(size_t)((j*TILE+y)*2)*(size_t)m->width+i*TILE*2,*b=a+m->width;
            int line=0;
            for (int x=0;x<TILE;x++) {
                const int p=a[2*x+diagonal],q=b[2*x+!diagonal];
                light+=p+q; d+=p-q; line+=(p-q)*(p-q);
            }
            d2+=line;
        }
        const float k=1.0f/(TILE*TILE);
        all[(j*across+i)*2]=(float)light*k/2-(float)m->black;
        all[(j*across+i)*2+1]=((float)d2*k-(float)d*k*(float)d*k)/2;
    }
}
static inline void merge_noise(struct coral_merge *m)
{
    enum { TILE=MERGE_NOISE_TILE, STEPS=24 };   // And ranges of light
    static const float edge[STEPS+1]={0,4,8,12,16,24,32,40,48,64,80,96,112,128,160,192,224,256,320,384,448,512,640,768,960};
    const int across=m->width/2/TILE,down=m->height/2/TILE;
    float *all=malloc(sizeof(float)*(size_t)(across*down)*2);
    double n=0,sx=0,sy=0,sxx=0,sxy=0;
    m->calm=4;
    m->shot=0.1f;
    if (!all) return;
    merge_all(m,all,down,1,merge_noise_lines);
    for (int s=0;s<STEPS;s++) {
        // The value a fifth of the tiles stay below, found by halving
        int count=0;
        float most=0,mean=0;
        for (int t=0;t<across*down;t++) if (all[2*t]>=edge[s] && all[2*t]<edge[s+1]) { count++; mean+=all[2*t]; if (all[2*t+1]>most) most=all[2*t+1]; }
        if (count<8) continue;
        mean/=(float)count;
        float low=0,high=most;
        for (int r=0;r<20;r++) {
            const float middle=(low+high)/2;
            int below=0;
            for (int t=0;t<across*down;t++) below+=all[2*t]>=edge[s] && all[2*t]<edge[s+1] && all[2*t+1]<middle;
            if (below*5<count) low=middle; else high=middle;
        }
        // Tiles of 256 quads scatter by a tenth: a fifth of them lie under 0.93 of what is true
        const double v=high/0.93,w=count;
        n+=w; sx+=w*mean; sy+=w*v; sxx+=w*mean*mean; sxy+=w*mean*v;
    }
    free(all);
    if (n<=0) return;
    const double bottom=n*sxx-sx*sx;
    double shot=bottom>n*n ? (n*sxy-sx*sy)/bottom : 0;
    if (shot<0) shot=0;
    double calm=(sy-shot*sx)/n;
    if (calm<0.1) { calm=0.1; if (sx>0) shot=sy/sx; }
    m->calm=(float)calm;
    m->shot=(float)shot;
}

static inline void merge_first_lines(struct coral_merge *m,void *with,int from,int to,int band)
{
    const size_t w=(size_t)m->width;
    (void)with;
    (void)band;
    for (size_t i=(size_t)from*w;i<(size_t)to*w;i++) m->sum[i]=(float)m->first.pixel[i]-(float)m->black;
    for (size_t i=(size_t)from/2*(w/2);i<(size_t)to/2*(w/2);i++) m->weight[i]=1;
}
static inline bool coral_merge_begin(struct coral_merge *m,const uint8_t *raw,uint32_t width,uint32_t height,uint32_t stride,uint32_t bayer,uint32_t black)
{
    memset(m,0,sizeof(*m));
    if (width<512 || height<512 || width%4 || height%2 || width>8192 || height>8192 || stride<width/4*5) return false;
    m->width=(int)width; m->height=(int)height; m->stride=(int)stride; m->bayer=(int)bayer; m->black=(int)black;
    const size_t pixels=(size_t)width*height,quads=pixels/4,tiles=(size_t)(width/2/MERGE_TILE+1)*(height/2/MERGE_TILE+1);
    m->sum=malloc(pixels*sizeof(float));
    m->weight=malloc(quads*sizeof(float));
    m->far=malloc(quads*sizeof(float));
    m->row=malloc((width+2)*sizeof(float)*MERGE_BANDS);
    m->shift=malloc(tiles*4);
    if (!merge_frame_room(&m->first,m->width,m->height) || !merge_frame_room(&m->next,m->width,m->height) || !m->sum || !m->weight || !m->far || !m->row || !m->shift) {
        coral_merge_free(m);
        return false;
    }
    merge_unpack(m,&m->first,raw,1);
    merge_noise(m);
    merge_all(m,NULL,m->height,2,merge_first_lines);
    m->frames=1;
    return m->ready=true;
}

// How unlike a part of the first frame is the same part of the other one, moved by DX, DY. Per value compared
static inline float merge_unlike(const struct merge_layer *a,const struct merge_layer *b,int x0,int y0,int x1,int y1,int dx,int dy)
{
    if (x0<0) x0=0;
    if (y0<0) y0=0;
    if (x0+dx<0) x0=-dx;
    if (y0+dy<0) y0=-dy;
    if (x1>a->w) x1=a->w;
    if (y1>a->h) y1=a->h;
    if (x1+dx>b->w) x1=b->w-dx;
    if (y1+dy>b->h) y1=b->h-dy;
    if (x1-x0<4 || y1-y0<4) return 1e9f;
    int64_t sum=0;
    for (int y=y0;y<y1;y++) {
        const int16_t *p=a->v+(size_t)y*(size_t)a->w,*q=b->v+(size_t)(y+dy)*(size_t)b->w+dx;
        int32_t line=0;
        for (int x=x0;x<x1;x++) line+=abs(p[x]-q[x]);
        sum+=line;
    }
    return (float)sum/(float)((x1-x0)*(y1-y0));
}
static inline void merge_seek(const struct merge_layer *a,const struct merge_layer *b,int x0,int y0,int x1,int y1,int reach,float dear,int *dx,int *dy)
{
    const int from_x=*dx,from_y=*dy;
    float best=1e30f;
    for (int y=-reach;y<=reach;y++) for (int x=-reach;x<=reach;x++) {
        // A step away has to be worth it, or tiles without anything in them would wander with the noise
        const float cost=merge_unlike(a,b,x0,y0,x1,y1,from_x+x,from_y+y)+dear*(float)(abs(x)+abs(y));
        if (cost<best) { best=cost; *dx=from_x+x; *dy=from_y+y; }
    }
}

// The loops that see every quad, plain enough for eight at a time. The variance of the
// difference of two sums of four, at the light both have: 8*(calm+shot*(p+q)/8)
static inline void merge_far(float *restrict far,const int16_t *restrict p,const int16_t *restrict q,int n,float calm,float shot)
{
    for (int x=0;x<n;x++) {
        const int d=p[x]-q[x],v=p[x]+q[x];
        const float f=(float)d;
        far[x]=f*f/(calm+shot*(float)(v>0 ? v : 0));
    }
}
static inline void merge_trust(float *restrict w,const float *restrict three,const float *restrict here,int n)
{
    for (int x=0;x<n;x++) {
        const float more=(three[x]+three[x+1]+three[x+2])*(1.0f/9)-1.3f,over=more>0 ? more : 0,trust=1/(1+over*over*2);
        w[x]=here[x]>=1e6f ? 0 : trust;
    }
}
static inline void merge_sum(float *restrict sum,const uint16_t *restrict from,const float *restrict w,int n,float black)
{
    for (int x=0;x<n;x++) {
        sum[2*x]+=w[x]*((float)from[2*x]-black);
        sum[2*x+1]+=w[x]*((float)from[2*x+1]-black);
    }
}

// Where each tile of the first frame is in the next one
struct merge_way { int gx,gy,across,down; float noise; };
static inline void merge_seek_lines(struct coral_merge *m,void *with,int from,int to,int band)
{
    const struct merge_way *way=with;
    const struct merge_layer *a=m->first.layer,*b=m->next.layer;
    const float noise=way->noise;
    (void)band;
    for (int j=from;j<to;j+=2) for (int i=0;i<way->across;i+=2) {
        int dx=way->gx*2,dy=way->gy*2;
        const int s=MERGE_TILE/2;       // Two tiles, in quarter size
        merge_seek(&a[2],&b[2],i*s/2-2,j*s/2-2,i*s/2+s+2,j*s/2+s+2,2,noise*0.05f,&dx,&dy);
        for (int q=0;q<4;q++) {
            const int ti=i+(q&1),tj=j+(q>>1);
            if (ti>=way->across || tj>=way->down) continue;
            int x=dx*2,y=dy*2;
            merge_seek(&a[1],&b[1],ti*s-2,tj*s-2,ti*s+s+2,tj*s+s+2,1,noise*0.08f,&x,&y);
            x*=2; y*=2;
            merge_seek(&a[0],&b[0],ti*MERGE_TILE,tj*MERGE_TILE,(ti+1)*MERGE_TILE,(tj+1)*MERGE_TILE,1,noise*0.08f,&x,&y);
            m->shift[(tj*way->across+ti)*2]=(int16_t)x;
            m->shift[(tj*way->across+ti)*2+1]=(int16_t)y;
        }
    }
}
// By how much more than noise each quad differs: 1 is noise alone
static inline void merge_far_lines(struct coral_merge *m,void *with,int first,int last,int band)
{
    const struct merge_way *way=with;
    const struct merge_layer *a=m->first.layer,*b=m->next.layer;
    const int W=a[0].w,H=a[0].h;
    (void)band;
    for (int y=first;y<last;y++) {
        const int16_t *p=a[0].v+(size_t)y*(size_t)W,*shift=m->shift+(size_t)(y/MERGE_TILE*way->across)*2;
        float *far=m->far+(size_t)y*(size_t)W;
        for (int t=0;t<way->across;t++) {
            const int dx=shift[2*t],dy=shift[2*t+1],x0=t*MERGE_TILE,x1=x0+MERGE_TILE<W ? x0+MERGE_TILE : W;
            // The part of this line that is there in the other frame
            const bool there=y+dy>=0 && y+dy<H;
            int from=x0+dx<0 ? -dx : x0,to=x1+dx>W ? W-dx : x1;
            if (!there || from>=to) from=to=x1;
            for (int x=x0;x<from;x++) far[x]=1e6f;
            for (int x=to;x<x1;x++) far[x]=1e6f;
            if (from<to) merge_far(far+from,p+from,b[0].v+((ptrdiff_t)(y+dy)*W+dx+from),to-from,m->calm*8,m->shot);
        }
    }
}
static inline void merge_sum_lines(struct coral_merge *m,void *with,int first,int last,int band)
{
    const struct merge_way *way=with;
    const int W=m->first.layer[0].w,H=m->first.layer[0].h;
    float *w=m->row+(size_t)band*((size_t)m->width+2),*three=w+W;
    for (int y=first;y<last;y++) {
        const int16_t *shift=m->shift+(size_t)(y/MERGE_TILE*way->across)*2;
        const float *here=m->far+(size_t)y*(size_t)W,*above=y ? here-W : here,*below=y+1<H ? here+W : here;
        for (int x=0;x<W;x++) three[x+1]=above[x]+here[x]+below[x];
        three[0]=three[1];
        three[W+1]=three[W];
        merge_trust(w,three,here,W);
        float *weight=m->weight+(size_t)y*(size_t)W,*s0=m->sum+(size_t)(2*y)*(size_t)m->width,*s1=s0+m->width;
        for (int x=0;x<W;x++) weight[x]+=w[x];
        for (int t=0;t<way->across;t++) {
            const int dx=shift[2*t],dy=shift[2*t+1],x0=t*MERGE_TILE,x1=x0+MERGE_TILE<W ? x0+MERGE_TILE : W;
            const int from=x0+dx<0 ? -dx : x0,to=x1+dx>W ? W-dx : x1;
            if (y+dy<0 || y+dy>=H || from>=to) continue;
            const uint16_t *q=m->next.pixel+((ptrdiff_t)(2*(y+dy))*m->width+2*(dx+from));
            merge_sum(s0+2*from,q,w+from,to-from,(float)m->black);
            merge_sum(s1+2*from,q+m->width,w+from,to-from,(float)m->black);
        }
    }
}

// False if the frame was of no use. LIGHT: this one's exposure over the first one's
static inline bool coral_merge_add(struct coral_merge *m,const uint8_t *raw,float light)
{
    if (!m->ready || !(light>0.5f && light<2)) return false;
    merge_unpack(m,&m->next,raw,fabsf(light-1)<0.004f ? 1 : 1/light);
    const struct merge_layer *a=m->first.layer,*b=m->next.layer;
    struct merge_way way={.across=(a[0].w+MERGE_TILE-1)/MERGE_TILE,.down=(a[0].h+MERGE_TILE-1)/MERGE_TILE};
    // Noise of one pixel at a middling light
    float mean=0;
    for (int i=0;i<a[3].w*a[3].h;i++) mean+=a[3].v[i];
    mean=mean/(float)(a[3].w*a[3].h)/4;
    way.noise=sqrtf(m->calm+m->shot*(mean>0 ? mean : 0));
    merge_seek(&a[3],&b[3],MERGE_FAR,MERGE_FAR,a[3].w-MERGE_FAR,a[3].h-MERGE_FAR,MERGE_FAR,way.noise*0.002f,&way.gx,&way.gy);
    merge_all(m,&way,way.down,2,merge_seek_lines);
    merge_all(m,&way,a[0].h,1,merge_far_lines);
    merge_all(m,&way,a[0].h,1,merge_sum_lines);
    m->frames++;
    return true;
}

// A pixel that shines by itself is in the same place in every frame, and stands out all the more
// without the noise: no light through a lens falls on one pixel and none of the eight around it.
static inline void merge_dots_lines(struct coral_merge *m,void *with,int from,int to,int band)
{
    const float *mean=with;
    const int W=m->width;
    for (int y=from<2 ? 2 : from;y<(to>m->height-2 ? m->height-2 : to);y++) {
        const float *v=mean+(size_t)y*(size_t)W;
        const float *up=v-2*W,*down=v+2*W;
        float *most=m->row+(size_t)band*((size_t)W+2);
        for (int x=2;x<W-2;x++) {
            const float a=v[x-2]>v[x+2] ? v[x-2] : v[x+2],b=up[x-2]>up[x+2] ? up[x-2] : up[x+2],c=down[x-2]>down[x+2] ? down[x-2] : down[x+2];
            const float d=up[x]>down[x] ? up[x] : down[x],e=a>b ? a : b,f=c>d ? c : d;
            most[x]=e>f ? e : f;
        }
        for (int x=2;x<W-2;x++) {
            if (v[x]<=most[x]+4) continue;              // Nearly all of them
            const float light=most[x]>0 ? most[x] : 0,limit=most[x]+5*sqrtf((m->calm+m->shot*light)/m->weight[(size_t)(y/2)*(size_t)(W/2)+(size_t)(x/2)])+0.15f*light;
            if (v[x]>limit) m->sum[(size_t)y*(size_t)W+(size_t)x]=most[x];
        }
    }
}
static inline void merge_mean_lines(struct coral_merge *m,void *with,int from,int to,int band)
{
    const int W=m->width/2;
    float *copy=with;
    (void)band;
    for (int y=from;y<to;y++) {
        float *sum=m->sum+(size_t)y*(size_t)m->width;
        const float *weight=m->weight+(size_t)(y/2)*(size_t)W;
        for (int x=0;x<W;x++) {
            const float k=1/weight[x];
            sum[2*x]*=k;
            sum[2*x+1]*=k;
        }
        if (copy) memcpy(copy+(size_t)y*(size_t)m->width,sum,(size_t)m->width*sizeof(float));
    }
}
struct merge_out { uint8_t *raw; double worth[MERGE_BANDS]; };
static inline void merge_pack_lines(struct coral_merge *m,void *with,int from,int to,int band)
{
    struct merge_out *o=with;
    const int W=m->width/2;
    double worth=0;
    for (int y=from;y<to;y++) {
        const float *sum=m->sum+(size_t)y*(size_t)m->width,*weight=m->weight+(size_t)(y/2)*(size_t)W;
        uint8_t *out=o->raw+(size_t)y*(size_t)m->stride;
        for (int x=0;x<m->width;x+=4,out+=5) {
            unsigned v[4];
            for (int i=0;i<4;i++) {
                const float f=sum[x+i]+(float)m->black+0.5f;
                v[i]=f<0 ? 0 : f>1023 ? 1023 : (unsigned)f;
                out[i]=(uint8_t)(v[i]>>2);
            }
            out[4]=(uint8_t)((v[0]&3)|(v[1]&3)<<2|(v[2]&3)<<4|(v[3]&3)<<6);
        }
        if (!(y&1)) for (int x=0;x<W;x++) worth+=weight[x];
    }
    o->worth[band]=worth;
}
// Packed as it came. Gives how many frames it is worth over the whole picture
static inline float coral_merge_end(struct coral_merge *m,uint8_t *raw)
{
    struct merge_out o={.raw=raw};
    if (m->frames>1) {
        float *copy=malloc((size_t)m->width*(size_t)m->height*sizeof(float));
        merge_all(m,copy,m->height,2,merge_mean_lines);
        if (copy) merge_all(m,copy,m->height,1,merge_dots_lines);
        free(copy);
    }
    merge_all(m,&o,m->height,2,merge_pack_lines);
    double worth=0;
    for (int i=0;i<MERGE_BANDS;i++) worth+=o.worth[i];
    return (float)(worth/((double)(m->width/2)*(m->height/2)));
}
