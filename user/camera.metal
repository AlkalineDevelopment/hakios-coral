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
static float4 four(device const uint *raw,constant Picture &p,int x,int y)
{
    // Past the edge the picture is mirrored, so that each place keeps its colour.
    int most_x=int(p.width/4)-1,most_y=int(p.height)-1;
    x=clamp(x,0,most_x);
    y=most_y-abs(most_y-abs(y));
    uint byte=uint(x)*5,i=uint(y)*p.words+(byte>>2),shift=(byte&3)*8;
    uint a=raw[i],b=raw[i+1],high=shift ? a>>shift|b<<(32-shift) : a,low=b>>shift;
    return float4(uint4(high<<2&1020,high>>6&1020,high>>14&1020,high>>22&1020)|(uint4(low,low>>2,low>>4,low>>6)&3))-p.black;
}
kernel void coral_unpack(device const uint *raw [[buffer(0)]],constant Picture &p [[buffer(1)]],device const float *grid [[buffer(2)]],
                         texture2d<float,access::write> to [[texture(0)]],uint2 at [[thread_position_in_grid]])
{
    if (at.x*4>=p.width || at.y>=p.height) return;
    int x=int(at.x),y=int(at.y);
    float4 v=four(raw,p,x,y),before=four(raw,p,x-1,y),after=four(raw,p,x+1,y),above=four(raw,p,x,y-2),below=four(raw,p,x,y+2);
    // A pixel far brighter or darker than the four next to it in its colour is a bad one.
    float4 left=float4(before.zw,v.xy),right=float4(v.zw,after.xy);
    float4 most=max(max(left,right),max(above,below)),least=min(min(left,right),min(above,below));
    float room=12+60*p.noise;
    v=clamp(v,least*0.7f-room,most*1.3f+room);
    float2 g=float2(at.x*4+1.5f,at.y)/float2(p.width-1,p.height-1)*float2(GRID_W-1,GRID_H-1);
    uint2 c=min(uint2(g),uint2(GRID_W-2,GRID_H-2));
    float2 f=g-float2(c);
    uint corner=c.y*GRID_W+c.x;
    float light[3]={1,1,1};
    if (p.shading) for (uint k=0;k<3;k++) {
        device const float *t=grid+k*GRID_W*GRID_H+corner;
        light[k]=mix(mix(t[0],t[1],f.x),mix(t[GRID_W],t[GRID_W+1],f.x),f.y);
    }
    // Every line has two colours in turn.
    uint line=(at.y&1)*2,even=line==p.bayer ? 0 : line==3-p.bayer ? 2 : 1,odd=line+1==p.bayer ? 0 : line+1==3-p.bayer ? 2 : 1;
    float4 balance=float2(p.wb[even],p.wb[odd]).xyxy,shade=float2(light[even],light[odd]).xyxy;
    // What is white for the sensor is white in every colour. Below black stays, or noise would tint the dark.
    v=min(v/p.white*balance,1.0f)*shade;
    for (uint n=0;n<4;n++) to.write(float4(v[n]),uint2(at.x*4+n,at.y));
}

// ---- 2: all three colours for each pixel (Malvar, He, Cutler 2004) ----------------------------
static float bright(float3 v) { return dot(v,float3(0.25f,0.5f,0.25f)); }
// Four pixels at once, red at the first of them. Out come the light of each and the colour of all.
kernel void coral_colours(texture2d<float,access::read> raw [[texture(0)]],texture2d<float,access::write> light [[texture(1)]],
                          texture2d<float,access::write> tint [[texture(2)]],constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    int2 size=int2(p.width,p.height),most=size-1,here=int2(at)*2-int2(p.bayer&1,p.bayer>>1);
    if (any(here>=size)) return;
#define R(dx,dy) raw.read(uint2(most-abs(most-abs(here+int2(dx,dy))))).x
    float a0=R(0,-2),a1=R(1,-2);
    float b0=R(-1,-1),b1=R(0,-1),b2=R(1,-1),b3=R(2,-1);
    float c0=R(-2,0),c1=R(-1,0),c2=R(0,0),c3=R(1,0),c4=R(2,0),c5=R(3,0);
    float d0=R(-2,1),d1=R(-1,1),d2=R(0,1),d3=R(1,1),d4=R(2,1),d5=R(3,1);
    float e0=R(-1,2),e1=R(0,2),e2=R(1,2),e3=R(2,2);
    float f0=R(0,3),f1=R(1,3);
#undef R
    // Red is at c2, green at c3 and d2, blue at d3.
    float around_red=a0+e1+c0+c4,around_blue=b2+f1+d1+d5;
    float3 red=float3(c2,(4*c2+2*(b1+d2+c1+c3)-around_red)/8,(6*c2+2*(b0+b2+d1+d3)-1.5f*around_red)/8);
    float3 blue=float3((6*d3+2*(c2+c4+e1+e3)-1.5f*around_blue)/8,(4*d3+2*(c3+e2+d2+d4)-around_blue)/8,d3);
    float corners=b1+b3+d2+d4;                                          // Of the green on the red line
    float3 first=float3((5*c3+4*(c2+c4)-corners-(c1+c5)+0.5f*(a1+e2))/8,c3,(5*c3+4*(b2+d3)-corners-(a1+e2)+0.5f*(c1+c5))/8);
    corners=c1+c3+e0+e2;                                                // And of the one on the blue line
    float3 second=float3((5*d2+4*(c2+e1)-corners-(b1+f0)+0.5f*(d0+d4))/8,d2,(5*d2+4*(d1+d3)-corners-(d0+d4)+0.5f*(b1+f0))/8);
    float4 v=float4(bright(red),bright(first),bright(second),bright(blue));
    for (int n=0;n<4;n++) {
        int2 to=here+int2(n&1,n>>1);
        if (all(to>=0) && all(to<size)) light.write(float4(v[n]),uint2(to));
    }
    float mean=dot(v,float4(0.25f));
    tint.write(float4((red+first+second+blue)*0.25f-mean,mean),at);
}

// ---- 3: less noise. Light keeps its edges, colour is smoothed further out --------------------
// How far two pixels may differ by noise alone at this light. More in brighter parts and at more gain.
static float spread(float light,float noise) { return sqrt(max(light,0.0f)*0.0016f*(0.05f+noise)+0.00002f+0.0012f*noise*noise); }

constant int2 around[12]={{-1,0},{1,0},{0,-1},{0,1},{-1,-1},{1,-1},{-1,1},{1,1},{-2,0},{2,0},{0,-2},{0,2}};
kernel void coral_light(texture2d<float,access::read> from [[texture(0)]],texture2d<float,access::write> to [[texture(1)]],
                        constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    if (at.x>=p.width || at.y>=p.height) return;
    int2 most=int2(p.width,p.height)-1;
    float here=from.read(at).x,sum=here,weight=1,k=1/(2.5f*spread(here,p.noise));
    for (uint i=0;i<12;i++) {
        float v=from.read(uint2(clamp(int2(at)+around[i],int2(0),most))).x,d=(v-here)*k;
        float w=(i<4 ? 0.8f : i<8 ? 0.6f : 0.35f)*exp(-d*d);
        sum+=v*w;
        weight+=w;
    }
    // In daylight nearly nothing is taken away.
    to.write(float4(mix(here,sum/weight,saturate(0.25f+2.5f*p.noise))),at);
}
// At half the size: that is all the colour a picture of iOS has. The light is the fourth number.
kernel void coral_tint(texture2d<float,access::read> from [[texture(0)]],texture2d<float,access::write> to [[texture(1)]],
                       constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    int2 most=int2(p.width,p.height)/2;
    if (any(int2(at)>most)) return;
    float4 centre=from.read(at);
    float k=1/(3.5f*spread(centre.w,p.noise)),weight=1;
    float3 sum=centre.xyz;
    int reach=p.noise>0.15f ? 2 : 1,far=p.noise>0.5f ? 2 : 1;
    for (int y=-reach;y<=reach;y++) for (int x=-reach;x<=reach;x++) {
        if (!x && !y) continue;
        float4 v=from.read(uint2(clamp(int2(at)+int2(x,y)*far,int2(0),most)));
        float d=(v.w-centre.w)*k,w=exp(-d*d-float(x*x+y*y)*0.12f);
        sum+=v.xyz*w;
        weight+=w;
    }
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
    float2 step=float2(p.crop[2],p.crop[3])/float2(p.out_width,p.out_height),q=max(step-1,0.0f)*0.25f*texel;
    float v;
    // Four samples for each pixel when the picture is made smaller, or edges would have stairs
    if (step.x>1.05f) v=(light.sample(s,uv+q).x+light.sample(s,uv-q).x+light.sample(s,uv+float2(q.x,-q.y)).x+light.sample(s,uv+float2(-q.x,q.y)).x)*0.25f;
    else v=light.sample(s,uv).x;
    if (p.sharp>0) {
        float2 r=texel*max(step,1.0f)*1.2f;
        float round=(light.sample(s,uv+float2(r.x,0)).x+light.sample(s,uv-float2(r.x,0)).x+light.sample(s,uv+float2(0,r.y)).x+light.sample(s,uv-float2(0,r.y)).x)*0.25f;
        float limit=0.25f*max(v,0.02f);
        v+=clamp((v-round)*p.sharp,-limit,limit);
    }
    // Its four pixels begin where red does.
    float3 c=tint.sample(s,(at+float2(p.bayer&1,p.bayer>>1))/2/float2(p.width/2+1,p.height/2+1)).xyz+v;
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

#if CORAL_BENCH
// ---- what things cost on this GPU, measured once by a build with messages (camera_gpu.m) ----
#define EACH uint2 at [[thread_position_in_grid]]
kernel void b_fill(texture2d<float,access::write> to [[texture(1)]],EACH) { to.write(float4(0.5f),at); }
kernel void b_copy(texture2d<float,access::read> from [[texture(0)]],texture2d<float,access::write> to [[texture(1)]],EACH) { to.write(from.read(at),at); }
kernel void b_copy_half(texture2d<half,access::read> from [[texture(0)]],texture2d<half,access::write> to [[texture(1)]],EACH) { to.write(from.read(at),at); }
kernel void b_read13(texture2d<float,access::read> from [[texture(0)]],texture2d<float,access::write> to [[texture(1)]],EACH)
{
    float s=from.read(at).x;
    for (uint i=0;i<12;i++) s+=from.read(uint2(int2(at)+around[i])).x;
    to.write(float4(s),at);
}
kernel void b_read13_half(texture2d<half,access::read> from [[texture(0)]],texture2d<half,access::write> to [[texture(1)]],EACH)
{
    half s=from.read(at).x;
    for (uint i=0;i<12;i++) s+=from.read(uint2(int2(at)+around[i])).x;
    to.write(half4(s),at);
}
kernel void b_gather4(texture2d<float,access::sample> from [[texture(0)]],texture2d<float,access::write> to [[texture(1)]],EACH)
{
    constexpr sampler s(coord::normalized,address::clamp_to_edge,filter::nearest);
    float2 uv=float2(at)/float2(2016,1512),t=1/float2(2016,1512);
    float4 v=from.gather(s,uv)+from.gather(s,uv+float2(2*t.x,0))+from.gather(s,uv+float2(0,2*t.y))+from.gather(s,uv+2*t);
    to.write(float4(v.x+v.y+v.z+v.w),at);
}
kernel void b_sample9(texture2d<float,access::sample> from [[texture(0)]],texture2d<float,access::write> to [[texture(1)]],EACH)
{
    constexpr sampler s(coord::normalized,address::clamp_to_edge,filter::linear);
    float2 uv=(float2(at)+0.3f)/float2(2016,1512),t=1.3f/float2(2016,1512);
    float v=0;
    for (int y=-1;y<=1;y++) for (int x=-1;x<=1;x++) v+=from.sample(s,uv+float2(x,y)*t).x;
    to.write(float4(v),at);
}
kernel void b_quad(texture2d<float,access::read> from [[texture(0)]],texture2d<float,access::write> to [[texture(1)]],EACH)
{
    for (uint i=0;i<4;i++) { uint2 q=at*2+uint2(i&1,i>>1); to.write(from.read(q),q); }
}
kernel void b_multiply64(texture2d<float,access::read> from [[texture(0)]],texture2d<float,access::write> to [[texture(1)]],EACH)
{
    float v=from.read(at).x,a=v*0.5f;
    for (uint i=0;i<64;i++) v=fma(v,a,0.25f);
    to.write(float4(v),at);
}
kernel void b_multiply64_half(texture2d<half,access::read> from [[texture(0)]],texture2d<half,access::write> to [[texture(1)]],EACH)
{
    half v=from.read(at).x,a=v*0.5h;
    for (uint i=0;i<64;i++) v=fma(v,a,0.25h);
    to.write(half4(v),at);
}
kernel void b_exp12(texture2d<float,access::read> from [[texture(0)]],texture2d<float,access::write> to [[texture(1)]],EACH)
{
    float v=from.read(at).x,s=0;
    for (uint i=0;i<12;i++) s+=exp(-v*float(i));
    to.write(float4(s),at);
}
#endif
