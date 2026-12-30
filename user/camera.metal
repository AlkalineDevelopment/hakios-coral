// SPDX-License-Identifier: MIT
// The cameras' pictures on the GPU: from the sensor's packed numbers to what iOS shows
// and keeps. The numbers come from HakiOS's camera_isp.c and the phone's own tuning.
// user/camera_gpu.m runs it, tools/camera_try.m does the same on a Mac.
#include <metal_stdlib>
using namespace metal;

// Only words of four bytes, laid out the same in C.
struct Picture {
    uint width,height,words,bayer;      // The sensor's picture, a line's words, where red is
    float black,white,digital,noise;    // noise: 0 in daylight, 1 at the sensor's most gain
    float wb[3];
    float ccm[9];
    float crop[4];                      // x, y, width, height of the part that is shown, in pixels
    uint out_width,out_height,turned,video;
    float sharp;
    uint shading;
};
constant uint GRID_W=17,GRID_H=13;

// ---- 1: ten bits a pixel, four in five bytes. Black, white balance, lens shading ---------
kernel void coral_unpack(device const uint *raw [[buffer(0)]],constant Picture &p [[buffer(1)]],device const float *grid [[buffer(2)]],
                         texture2d<float,access::write> to [[texture(0)]],uint2 at [[thread_position_in_grid]])
{
    if (at.x*4>=p.width || at.y>=p.height) return;
    uint byte=at.x*5,i=at.y*p.words+(byte>>2),shift=(byte&3)*8;
    uint a=raw[i],b=raw[i+1],four=shift ? a>>shift|b<<(32-shift) : a,low=b>>shift&255;
    float2 g=float2(at.x*4+1.5f,at.y)/float2(p.width-1,p.height-1)*float2(GRID_W-1,GRID_H-1);
    uint2 c=min(uint2(g),uint2(GRID_W-2,GRID_H-2));
    float2 f=g-float2(c);
    uint corner=c.y*GRID_W+c.x;
    float light[3]={1,1,1};
    if (p.shading) for (uint k=0;k<3;k++) {
        device const float *t=grid+k*GRID_W*GRID_H+corner;
        light[k]=mix(mix(t[0],t[1],f.x),mix(t[GRID_W],t[GRID_W+1],f.x),f.y);
    }
    for (uint n=0;n<4;n++) {
        uint site=(at.y&1)*2+(n&1),k=site==p.bayer ? 0 : site==3-p.bayer ? 2 : 1;
        float v=(float((four>>(8*n)&255)<<2|(low>>(2*n)&3))-p.black)/p.white;
        // What is white for the sensor is white in every colour. Below black stays, or noise would tint the dark.
        to.write(float4(min(v*p.wb[k],1.0f)*light[k]),uint2(at.x*4+n,at.y));
    }
}

// ---- 2: all three colours for each pixel (Malvar, He, Cutler 2004) ----------------------------
kernel void coral_colours(texture2d<float,access::read> raw [[texture(0)]],texture2d<float,access::write> to [[texture(1)]],
                          constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    if (at.x>=p.width || at.y>=p.height) return;
    // Past the edge the picture is mirrored, so that each site keeps its colour.
    int2 most=int2(p.width,p.height)-1,here=int2(at);
#define R(dx,dy) raw.read(uint2(most-abs(most-abs(here+int2(dx,dy))))).x
    float c=R(0,0),n=R(0,-1),s=R(0,1),w=R(-1,0),e=R(1,0);
    float nn=R(0,-2),ss=R(0,2),ww=R(-2,0),ee=R(2,0),d=R(-1,-1)+R(1,-1)+R(-1,1)+R(1,1);
#undef R
    uint site=(at.y&1)*2+(at.x&1);
    float cross=(4*c+2*(n+s+e+w)-(nn+ss+ee+ww))/8;                  // Green where red or blue is
    float side=(5*c+4*(e+w)-d-(ee+ww)+0.5f*(nn+ss))/8;              // On green, from the left and right
    float tall=(5*c+4*(n+s)-d-(nn+ss)+0.5f*(ee+ww))/8;              // On green, from above and below
    float other=(6*c+2*d-1.5f*(nn+ss+ee+ww))/8;                     // Red where blue is, and blue where red is
    float3 v;
    if (site==p.bayer) v=float3(c,cross,other);
    else if (site==3-p.bayer) v=float3(other,cross,c);
    else v=(site>>1)==(p.bayer>>1) ? float3(side,c,tall) : float3(tall,c,side);
    to.write(float4(v,1),at);
}

// ---- 3: less noise. Light keeps its edges, colour is smoothed further out --------------------
static float bright(float3 v) { return dot(v,float3(0.25f,0.5f,0.25f)); }
// How far two pixels may differ by noise alone at this light. More in brighter parts and at more gain.
static float spread(float light,float noise) { return sqrt(max(light,0.0f)*0.0016f*(0.05f+noise)+0.00002f+0.0012f*noise*noise); }

constant int2 around[12]={{-1,0},{1,0},{0,-1},{0,1},{-1,-1},{1,-1},{-1,1},{1,1},{-2,0},{2,0},{0,-2},{0,2}};
kernel void coral_light(texture2d<float,access::read> from [[texture(0)]],texture2d<float,access::write> to [[texture(1)]],
                        constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    if (at.x>=p.width || at.y>=p.height) return;
    int2 most=int2(p.width,p.height)-1;
    float here=bright(from.read(at).xyz),sum=here,weight=1,k=1/(2.5f*spread(here,p.noise));
    for (uint i=0;i<12;i++) {
        float v=bright(from.read(uint2(clamp(int2(at)+around[i],int2(0),most))).xyz),d=(v-here)*k;
        float w=(i<4 ? 0.8f : i<8 ? 0.6f : 0.35f)*exp(-d*d);
        sum+=v*w;
        weight+=w;
    }
    // In daylight nearly nothing is taken away.
    to.write(float4(mix(here,sum/weight,saturate(0.25f+2.5f*p.noise))),at);
}
// At half the size: that is all the colour a picture of iOS has.
kernel void coral_tint(texture2d<float,access::read> from [[texture(0)]],texture2d<float,access::write> to [[texture(1)]],
                       constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    uint2 half_size=uint2(p.width,p.height)/2;
    if (any(at>=half_size)) return;
    int2 most=int2(half_size)-1;
#define T(q) ((from.read(uint2(q)*2).xyz+from.read(uint2(q)*2+uint2(1,0)).xyz+from.read(uint2(q)*2+uint2(0,1)).xyz+from.read(uint2(q)*2+uint2(1,1)).xyz)*0.25f)
    float3 centre=T(at);
    float here=bright(centre),k=1/(3.5f*spread(here,p.noise));
    float3 sum=centre-here;
    float weight=1;
    int reach=p.noise>0.15f ? 2 : 1;
    for (int y=-reach;y<=reach;y++) for (int x=-reach;x<=reach;x++) {
        if (!x && !y) continue;
        float3 v=T(clamp(int2(at)+int2(x,y)*(p.noise>0.5f ? 2 : 1),int2(0),most));
        float light=bright(v),d=(light-here)*k,w=exp(-d*d-float(x*x+y*y)*0.12f);
        sum+=(v-light)*w;
        weight+=w;
    }
#undef T
    to.write(float4(sum/weight,1),at);
}

// ---- 4: the size iOS wants, its colours, its two planes ------------------------------------------
static float curve(float v)
{
    v=saturate(v);
    v=v<=0.0031308f ? 12.92f*v : 1.055f*pow(v,1/2.4f)-0.055f;
    // A touch of contrast around the middle, nothing at the ends.
    return mix(v,v*v*(3-2*v),0.18f);
}
static float3 shown(constant Picture &p,texture2d<float> light,texture2d<float> tint,float2 at)
{
    constexpr sampler s(coord::normalized,address::clamp_to_edge,filter::linear);
    float2 size=float2(p.width,p.height),uv=at/size,texel=1/size;
    // Four samples make one pixel: no stairs when it is made smaller, no change when it is not.
    float2 step=float2(p.crop[2],p.crop[3])/float2(p.out_width,p.out_height),q=max(step-1,0.0f)*0.25f*texel;
    float v=(light.sample(s,uv+q).x+light.sample(s,uv-q).x+light.sample(s,uv+float2(q.x,-q.y)).x+light.sample(s,uv+float2(-q.x,q.y)).x)*0.25f;
    if (p.sharp>0) {
        float2 r=texel*max(step,1.0f)*1.2f;
        float round=(light.sample(s,uv+float2(r.x,0)).x+light.sample(s,uv-float2(r.x,0)).x+light.sample(s,uv+float2(0,r.y)).x+light.sample(s,uv-float2(0,r.y)).x)*0.25f;
        float limit=0.25f*max(v,0.02f);
        v+=clamp((v-round)*p.sharp,-limit,limit);
    }
    float3 c=tint.sample(s,uv).xyz+v;
    c=float3(dot(c,float3(p.ccm[0],p.ccm[1],p.ccm[2])),dot(c,float3(p.ccm[3],p.ccm[4],p.ccm[5])),dot(c,float3(p.ccm[6],p.ccm[7],p.ccm[8])))*p.digital;
    // A colour too bright for the screen goes to white and does not turn into another one.
    float top=max3(c.x,c.y,c.z);
    if (top>1) c=mix(c/top,float3(1),saturate((top-1)*0.7f));
    return float3(curve(c.x),curve(c.y),curve(c.z));
}
kernel void coral_show(texture2d<float> light [[texture(0)]],texture2d<float> tint [[texture(1)]],texture2d<float,access::write> luma [[texture(2)]],
                       texture2d<float,access::write> chroma [[texture(3)]],constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    uint2 size=uint2(p.out_width,p.out_height);
    if (any(at*2>=size)) return;
    float2 scale=float2(p.crop[2],p.crop[3])/float2(size);
    float3 sum=0;
    for (uint i=0;i<4;i++) {
        uint2 to=at*2+uint2(i&1,i>>1),of=p.turned ? size-1-to : to;
        float3 c=shown(p,light,tint,float2(p.crop[0],p.crop[1])+(float2(of)+0.5f)*scale);
        float y=dot(c,float3(0.299f,0.587f,0.114f));
        sum+=c;
        if (all(to<size)) luma.write(float4(p.video ? (y*219+16)/255 : y),to);
    }
    sum*=0.25f;
    float y=dot(sum,float3(0.299f,0.587f,0.114f));
    float2 cc=float2((sum.z-y)*0.564334f,(sum.x-y)*0.713267f)*(p.video ? 224.0f/255 : 1)+128.0f/255;
    chroma.write(float4(cc,0,0),at);
}
