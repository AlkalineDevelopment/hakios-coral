// SPDX-License-Identifier: MIT
// The cameras' pictures on the GPU: from the sensor's packed numbers to what iOS shows
// and keeps. The numbers come from HakiOS's camera_isp.c and the phone's own tuning.
// user/camera_gpu.m runs it, tools/camera_try.m does the same on a Mac.
#include <metal_stdlib>
using namespace metal;

// What slows this GPU down is the way to the RAM and hardly ever the sums. So a frame is made in
// bands: all steps for some lines, then for the next. What lies between two steps is a ring of
// RING lines that is used again and again and never leaves the system cache: line y of the sensor
// is at y modulo RING, above and below the picture too, where it is mirrored. A sampler that
// repeats finds it there by itself. Four pixels side by side are read and written as one.
// Half precision is twice as quick here and enough: the sensor has ten bits.

// Only words of four bytes, laid out the same in C.
struct Picture {
    uint width,height;                  // The sensor's picture. Red is first
    float black,white,noise;            // noise: 0 in daylight, 1 at the sensor's most gain
    float wb[3];
    float ccm[9];                       // With the digital gain
    float crop[4];                      // x, y, width, height of the part that is shown, in pixels
    uint out_width,out_height,turned,video;
    float sharp;
    uint shading;
    int first;                          // The first line that a step makes, of the sensor or, in pairs, of the picture
    uint rows,ring;
};
constant float GRID_W=17,GRID_H=13;
constant int PAD=4;                     // Beside the sensor's picture, so that nobody looks past its edge
// Where line N after a step's first one goes
static uint place(constant Picture &p,uint n) { int r=int(p.ring),y=p.first%r; y=(y<0 ? y+r : y)+int(n); return uint(y<r ? y : y-r); }

// ---- 1: ten bits a pixel, four in five bytes. Black, white balance, lens shading ---------
// The numbers come as a texture of words: this GPU keeps those near, and buffers it does not.
static float4 four(texture2d<uint,access::read> raw,constant Picture &p,int x,int y)
{
    // Past the edge the picture is mirrored, so that each place keeps its colour.
    int most_x=int(p.width/4)-1,most_y=int(p.height)-1;
    x=clamp(x,0,most_x);
    y=most_y-abs(most_y-abs(y));
    uint byte=uint(x)*5,i=byte>>2,shift=(byte&3)*8;
    uint a=raw.read(uint2(i,y)).x,b=raw.read(uint2(i+1,y)).x,high=shift ? a>>shift|b<<(32-shift) : a,low=b>>shift;
    return float4(uint4(high<<2&1020,high>>6&1020,high>>14&1020,high>>22&1020)|(uint4(low,low>>2,low>>4,low>>6)&3))-p.black;
}
kernel void coral_unpack(texture2d<half,access::write> to [[texture(0)]],texture2d<uint,access::read> raw [[texture(1)]],
                         texture2d<float,access::sample> grid [[texture(2)]],constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    int x=int(at.x)-1,y=p.first+int(at.y);
    if (x>int(p.width/4)) return;
    float4 v=four(raw,p,x,y),before=four(raw,p,x-1,y),after=four(raw,p,x+1,y),above=four(raw,p,x,y-2),below=four(raw,p,x,y+2);
    // A pixel far brighter or darker than the four next to it in its colour is a bad one.
    float4 left=float4(before.zw,v.xy),right=float4(v.zw,after.xy);
    float4 most=max(max(left,right),max(above,below)),least=min(min(left,right),min(above,below));
    float room=12+60*p.noise;
    v=clamp(v,least*0.7f-room,most*1.3f+room);
    // The grid's outer points lie on the picture's edge.
    constexpr sampler smooth(coord::normalized,address::clamp_to_edge,filter::linear);
    float2 g=float2(x*4+1.5f,y)/float2(p.width-1,p.height-1)*float2(GRID_W-1,GRID_H-1)+0.5f;
    float4 light=p.shading ? grid.sample(smooth,g/float2(GRID_W,GRID_H)) : float4(1);
    // Every line has two colours in turn: red and green, green and blue.
    uint even=y&1,odd=even+1;
    float4 balance=float2(p.wb[even],p.wb[odd]).xyxy,shade=float2(light[even],light[odd]).xyxy;
    // What is white for the sensor is white in every colour. Below black stays, or noise would tint the dark.
    to.write(half4(min(v/p.white*balance,1.0f)*shade),uint2(at.x,place(p,at.y)));
}

// ---- 2: all three colours for each pixel (Malvar, He, Cutler 2004) ----------------------------
static half bright(half3 v) { return dot(v,half3(0.25h,0.5h,0.25h)); }
constexpr sampler near(coord::normalized,s_address::clamp_to_edge,t_address::repeat,filter::linear);
// Four by two pixels at a time, and from two more on every side: twelve times four.
struct Around { half4 g[12]; };
static inline __attribute__((always_inline)) Around around(texture2d<half,access::sample> from,int2 here,float2 texel)
{
    Around s;
    // Not a loop: the numbers of one stay in memory, and that is six times as slow on this GPU.
#define FOUR(i) s.g[i]=from.gather(near,(float2(here)+float2(i%4*2-1,i/4*2-1))*texel)
    FOUR(0); FOUR(1); FOUR(2); FOUR(3); FOUR(4); FOUR(5); FOUR(6); FOUR(7); FOUR(8); FOUR(9); FOUR(10); FOUR(11);
#undef FOUR
    return s;
}
// The pixel at x, y from there. Only ever with plain numbers: nothing of it is left when it runs
#define AT(x,y) s.g[((y)+2)/2*4+((x)+2)/2][(y)&1 ? (x)&1 ? 1 : 0 : (x)&1 ? 2 : 3]

// Red is at N,0, green at 1 and 2, blue at 3 of the four. Out come the light of each and the colour of all.
#define CELL(N) \
    half r##N=AT(N,0),g##N=AT(N+1,0),h##N=AT(N,1),b##N=AT(N+1,1); \
    half around_red##N=AT(N,-2)+AT(N,2)+AT(N-2,0)+AT(N+2,0),around_blue##N=AT(N+1,-1)+AT(N+1,3)+AT(N-1,1)+AT(N+3,1); \
    half3 red##N=half3(r##N,(4*r##N+2*(AT(N,-1)+h##N+AT(N-1,0)+g##N)-around_red##N)/8,(6*r##N+2*(AT(N-1,-1)+AT(N+1,-1)+AT(N-1,1)+b##N)-1.5h*around_red##N)/8); \
    half3 blue##N=half3((6*b##N+2*(r##N+AT(N+2,0)+AT(N,2)+AT(N+2,2))-1.5h*around_blue##N)/8,(4*b##N+2*(g##N+AT(N+1,2)+h##N+AT(N+2,1))-around_blue##N)/8,b##N); \
    half corners##N=AT(N,-1)+AT(N+2,-1)+h##N+AT(N+2,1),across##N=AT(N-1,0)+AT(N+3,0),down##N=AT(N+1,-2)+AT(N+1,2); \
    half3 first##N=half3((5*g##N+4*(r##N+AT(N+2,0))-corners##N-across##N+0.5h*down##N)/8,g##N,(5*g##N+4*(AT(N+1,-1)+b##N)-corners##N-down##N+0.5h*across##N)/8); \
    corners##N=AT(N-1,0)+g##N+AT(N-1,2)+AT(N+1,2); across##N=AT(N-2,1)+AT(N+2,1); down##N=AT(N,-1)+AT(N,3); \
    half3 second##N=half3((5*h##N+4*(r##N+AT(N,2))-corners##N-down##N+0.5h*across##N)/8,h##N,(5*h##N+4*(AT(N-1,1)+b##N)-corners##N-across##N+0.5h*down##N)/8); \
    half4 v##N=half4(bright(red##N),bright(first##N),bright(second##N),bright(blue##N)); \
    half mean##N=dot(v##N,half4(0.25h)); \
    tint.write(half4((red##N+first##N+second##N+blue##N)*0.25h-mean##N,mean##N),uint2(at.x*2+N/2,to/2))
kernel void coral_colours(texture2d<half,access::sample> raw [[texture(0)]],texture2d<half,access::write> light [[texture(1)]],
                          texture2d<half,access::write> tint [[texture(2)]],constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    if (at.x*4>=p.width) return;
    Around s=around(raw,int2(at.x*4+PAD,p.first+int(at.y)*2),1/float2(p.width+2*PAD,p.ring));
    uint to=place(p,at.y*2);
    CELL(0);
    CELL(2);
    light.write(half4(v0.xy,v2.xy),uint2(at.x,to));
    light.write(half4(v0.zw,v2.zw),uint2(at.x,to+1));
}

// ---- 3: less noise. Light keeps its edges, colour is smoothed further out --------------------
// One over how far two pixels may differ by noise alone at this light. More in brighter parts and at more gain.
static half4 strict(half4 light,float noise) { return rsqrt(max(light,0.0h)*half(0.0016f*(0.05f+noise))+half(0.00002f+0.0012f*noise*noise)); }
// What another pixel counts, from 1 for the same light down to nothing
static half4 like(half4 d) { return saturate(1-0.3h*d*d); }
static half like(half d) { return saturate(1-0.3h*d*d); }

kernel void coral_light(texture2d<half,access::sample> from [[texture(0)]],texture2d<half,access::write> to [[texture(1)]],
                        constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    if (at.x*4>=p.width) return;
    Around s=around(from,int2(at.x*4,p.first+int(at.y)*2),1/float2(p.width,p.ring));
    uint line=place(p,at.y*2);
    // In daylight nearly nothing is taken away.
    half much=saturate(half(0.25f+2.5f*p.noise));
#define LINE(dx,dy) half4(AT(dx,dy),AT(1+dx,dy),AT(2+dx,dy),AT(3+dx,dy))
    // Twelve pixels around each one in four groups. A group's mean has less noise of its own, which
    // makes the comparison surer, and costs little more than one pixel.
#define SIDE(a,b,c,d,e,f) v=(LINE(a,b)+LINE(c,d)+LINE(e,f))*(1/3.0h); w=3*like((v-here)*k); sum+=v*w; weight+=w; all+=v
#define ROW(Y) { \
        half4 here=LINE(0,Y),sum=here,weight=1,all=0,k=strict(here,p.noise)*0.8h,v,w; \
        SIDE(-1,Y,-2,Y,-1,Y-1); SIDE(0,Y-1,0,Y-2,1,Y-1); SIDE(1,Y,2,Y,1,Y+1); SIDE(0,Y+1,0,Y+2,-1,Y+1); \
        half4 calm=sum/weight; \
        v=mix(here,calm,much); \
        /* A little more of what stands out from around it, as the lens has softened it, within limits */ \
        half4 limit=0.25h*max(v,0.02h); \
        to.write(v+clamp((v-all*0.25h)*half(p.sharp),-limit,limit),uint2(at.x,line+Y)); \
    }
    ROW(0)
    ROW(1)
}
// At half the size: that is all the colour a picture of iOS has. The light is the fourth number.
kernel void coral_tint(texture2d<half,access::sample> from [[texture(0)]],texture2d<half,access::write> to [[texture(1)]],
                       constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    if (at.x*2>=p.width) return;
    float2 texel=2/float2(p.width,p.ring),uv=(float2(at.x,p.first/2+int(at.y))+0.5f)*texel;
    half4 centre=from.sample(near,uv);
    half k=strict(centre.wwww,p.noise).x*half(1/3.5f),weight=1;
    half3 sum=centre.xyz;
    // Between the pixels each sample is the mean of four: with nine a wide part is seen.
    float2 far=texel*(p.noise>0.5f ? 3.5f : p.noise>0.15f ? 2.5f : 1.5f);
    for (int y=-1;y<=1;y++) for (int x=-1;x<=1;x++) {
        if (!x && !y) continue;
        half4 v=from.sample(near,uv+float2(x,y)*far);
        half w=like((v.w-centre.w)*k)*(x && y ? 1.4h : 2.0h);
        sum+=v.xyz*w;
        weight+=w;
    }
    to.write(half4(sum/weight,1),uint2(at.x,place(p,at.y*2)/2));
}

// ---- 4: the size iOS wants, its colours, its two planes ------------------------------------------
// The part of the sensor's picture that is shown, for one size
constant float CURVE=1024;
struct Part { float2 step,from,texel; half3 row0,row1,row2,grey; uint2 size; };
static inline Part part(constant Picture &p)
{
    Part q;
    q.size=uint2(p.out_width,p.out_height);
    q.step=float2(p.crop[2],p.crop[3])/float2(q.size);
    q.from=float2(p.crop[0],p.crop[1]);
    q.texel=1/float2(p.width,p.ring);
    q.row0=half3(p.ccm[0],p.ccm[1],p.ccm[2]);
    q.row1=half3(p.ccm[3],p.ccm[4],p.ccm[5]);
    q.row2=half3(p.ccm[6],p.ccm[7],p.ccm[8]);
    // The light goes through the matrix as one number
    q.grey=half3(dot(q.row0,1),dot(q.row1,1),dot(q.row2,1));
    return q;
}
// Four pixels, two by two from AT on: the brightness of each, and in the last two numbers their colour
struct Quad { half4 luma; half2 chroma; };
static inline __attribute__((always_inline)) Quad drawn(texture2d<half,access::sample> light,texture2d<half,access::sample> tint,
                                                       texture2d<half,access::sample> curve,constant Picture &p,thread const Part &q,uint2 at)
{
    Quad out;
    // One colour for four pixels, their own light for each
    float2 middle=q.from+(float2(p.turned ? q.size-2-at : at)+1)*q.step;
    half3 colour=tint.sample(near,middle*q.texel).xyz,sum=0;
    colour=half3(dot(q.row0,colour),dot(q.row1,colour),dot(q.row2,colour));
#define BENT(v) curve.sample(near,float2(float(v)*((CURVE-1)/CURVE)+0.5f/CURVE,0.5f)).x
#define ONE(i) { \
        uint2 to=at+uint2(i&1,i>>1),of=p.turned ? q.size-1-to : to; \
        half3 c=colour+q.grey*light.sample(near,(q.from+(float2(of)+0.5f)*q.step)*q.texel).x; \
        /* A colour too bright for the screen goes to white and does not turn into another one. */ \
        half top=max(max3(c.x,c.y,c.z),1.0h); \
        c=mix(c*(1/top),half3(1),saturate((top-1)*0.7h)); \
        c=half3(BENT(c.x),BENT(c.y),BENT(c.z)); \
        sum+=c; \
        out.luma[i]=dot(c,half3(0.299h,0.587h,0.114h)); \
    }
    ONE(0) ONE(1) ONE(2) ONE(3)
#undef ONE
#undef BENT
    sum*=0.25h;
    half y=dot(sum,half3(0.299h,0.587h,0.114h));
    out.chroma=half2((sum.z-y)*0.564334h,(sum.x-y)*0.713267h)*(p.video ? half(224.0f/255) : 1.0h)+half(128.0f/255);
    if (p.video) out.luma=out.luma*half(219.0f/255)+half(16.0f/255);
    return out;
}
kernel void coral_show(texture2d<half,access::sample> light [[texture(0)]],texture2d<half,access::sample> tint [[texture(1)]],
                       texture2d<half,access::write> luma [[texture(2)]],texture2d<half,access::write> chroma [[texture(3)]],
                       texture2d<half,access::sample> curve [[texture(4)]],constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    Part q=part(p);
    uint2 pair=uint2(at.x,uint(p.first)+at.y),here=pair*2;
    if (at.y>=p.rows || any(here>=q.size)) return;
    Quad a=drawn(light,tint,curve,p,q,here);
    if (all(here<q.size)) luma.write(half4(a.luma.x),here);
    if (here.x+1<q.size.x) luma.write(half4(a.luma.y),here+uint2(1,0));
    if (here.y+1<q.size.y) luma.write(half4(a.luma.z),here+uint2(0,1));
    if (all(here+1<q.size)) luma.write(half4(a.luma.w),here+1);
    chroma.write(half4(a.chroma,0,0),pair);
}
// The same through textures a quarter and half as wide, for a width of whole fours
kernel void coral_show_four(texture2d<half,access::sample> light [[texture(0)]],texture2d<half,access::sample> tint [[texture(1)]],
                            texture2d<half,access::write> luma [[texture(2)]],texture2d<half,access::write> chroma [[texture(3)]],
                            texture2d<half,access::sample> curve [[texture(4)]],constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    Part q=part(p);
    uint2 pair=uint2(at.x,uint(p.first)+at.y),here=pair*uint2(4,2);
    if (at.y>=p.rows || any(here>=q.size)) return;
    Quad a=drawn(light,tint,curve,p,q,here),b=drawn(light,tint,curve,p,q,here+uint2(2,0));
    luma.write(half4(a.luma.xy,b.luma.xy),uint2(at.x,here.y));
    if (here.y+1<q.size.y) luma.write(half4(a.luma.zw,b.luma.zw),uint2(at.x,here.y+1));
    chroma.write(half4(a.chroma,b.chroma),pair);
}

// ---- a picture in another size and turned, for VideoToolbox (camera_gpu.m) ------------------------
struct Scale {
    float from[2],across[2],down[2];    // Where the new picture's corner is in the old one, and its two sides
    uint width,height,out_width,out_height;
    float scale_y,add_y,scale_c;        // From one range of numbers to the other
};
kernel void coral_scale(texture2d<float,access::sample> luma [[texture(0)]],texture2d<float,access::sample> chroma [[texture(1)]],
                        texture2d<float,access::write> to_luma [[texture(2)]],texture2d<float,access::write> to_chroma [[texture(3)]],
                        constant Scale &s [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    constexpr sampler smooth(coord::normalized,address::clamp_to_edge,filter::linear);
    uint2 size=uint2(s.out_width,s.out_height);
    if (any(at*2>=size)) return;
    float2 texel=1/float2(s.width,s.height),from=float2(s.from[0],s.from[1])*texel;
    float2 across=float2(s.across[0],s.across[1])/float(size.x)*texel,down=float2(s.down[0],s.down[1])/float(size.y)*texel;
    // Made much smaller, each pixel is the mean of four samples, each of them of four pixels.
    float2 q=(across+down)*0.25f,r=(across-down)*0.25f,step=(abs(across)+abs(down))/texel;
    for (uint i=0;i<4;i++) {
        uint2 to=at*2+uint2(i&1,i>>1);
        float2 uv=from+(float(to.x)+0.5f)*across+(float(to.y)+0.5f)*down;
        float y=max(step.x,step.y)<1.6f ? luma.sample(smooth,uv).x : (luma.sample(smooth,uv+q).x+luma.sample(smooth,uv-q).x+luma.sample(smooth,uv+r).x+luma.sample(smooth,uv-r).x)*0.25f;
        if (all(to<size)) to_luma.write(float4(y*s.scale_y+s.add_y),to);
    }
    float2 c=chroma.sample(smooth,from+float(at.x*2+1)*across+float(at.y*2+1)*down).xy;
    to_chroma.write(float4((c-128.0f/255)*s.scale_c+128.0f/255,0,0),at);
}
