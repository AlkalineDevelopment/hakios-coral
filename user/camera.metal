// SPDX-License-Identifier: MIT
// The cameras' pictures on the GPU: from the sensor's packed numbers to what iOS shows
// and keeps. The numbers come from HakiOS's camera_isp.c and the phone's own tuning.
// user/camera_gpu.m runs it, tools/camera_try.m does the same on a Mac.
#include <metal_stdlib>
using namespace metal;

// Half precision is twice as quick here and enough: the sensor has ten bits. Pixels are read
// four at a time where a kernel needs a whole neighbourhood, which is most of what it does.

// Only words of four bytes, laid out the same in C.
struct Picture {
    uint width,height,bayer;            // The sensor's picture and where red is
    float black,white,noise;            // noise: 0 in daylight, 1 at the sensor's most gain
    float wb[3];
    float ccm[9];                       // With the digital gain
    float crop[4];                      // x, y, width, height of the part that is shown, in pixels
    uint out_width,out_height,turned,video;
    float sharp;
    uint shading;
};
constant float GRID_W=17,GRID_H=13;
constant int PAD=4;                     // Around the sensor's picture, so that nobody looks past its edge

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
kernel void coral_unpack(texture2d<float,access::write> to [[texture(0)]],texture2d<uint,access::read> raw [[texture(1)]],
                         texture2d<float,access::sample> grid [[texture(2)]],constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    int x=int(at.x)-1,y=int(at.y)-PAD;
    if (x>int(p.width/4) || y>=int(p.height)+PAD) return;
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
    // Every line has two colours in turn.
    uint line=(y&1)*2,even=line==p.bayer ? 0 : line==3-p.bayer ? 2 : 1,odd=line+1==p.bayer ? 0 : line+1==3-p.bayer ? 2 : 1;
    float4 balance=float2(p.wb[even],p.wb[odd]).xyxy,shade=float2(light[even],light[odd]).xyxy;
    // What is white for the sensor is white in every colour. Below black stays, or noise would tint the dark.
    v=min(v/p.white*balance,1.0f)*shade;
    for (uint n=0;n<4;n++) to.write(float4(v[n]),uint2(at.x*4+n,at.y));
}

// ---- 2: all three colours for each pixel (Malvar, He, Cutler 2004) ----------------------------
static half bright(half3 v) { return dot(v,half3(0.25h,0.5h,0.25h)); }
constexpr sampler near(coord::normalized,address::clamp_to_edge,filter::linear);
// Nine times four pixels: two to the left of and above HERE to three to the right and below.
struct Six { half4 g[9]; };
static inline __attribute__((always_inline)) Six six(texture2d<half,access::sample> from,float2 here,float2 texel)
{
    Six s;
    // Not a loop: the numbers of one stay in memory, and that is six times as slow on this GPU.
#define FOUR(i) s.g[i]=from.gather(near,(here+float2(i%3*2-1,i/3*2-1))*texel)
    FOUR(0); FOUR(1); FOUR(2); FOUR(3); FOUR(4); FOUR(5); FOUR(6); FOUR(7); FOUR(8);
#undef FOUR
    return s;
}
// The pixel at x, y from there. Only ever with plain numbers: nothing of it is left when it runs
#define AT(x,y) s.g[((y)+2)/2*3+((x)+2)/2][(y)&1 ? (x)&1 ? 1 : 0 : (x)&1 ? 2 : 3]
// Four pixels at once, red at the first of them. Out come the light of each and the colour of all.
kernel void coral_colours(texture2d<half,access::sample> raw [[texture(0)]],texture2d<half,access::write> light [[texture(1)]],
                          texture2d<half,access::write> tint [[texture(2)]],constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    int2 size=int2(p.width,p.height),here=int2(at)*2-int2(p.bayer&1,p.bayer>>1);
    if (any(here>=size)) return;
    Six s=six(raw,float2(here+PAD),1/float2(size+2*PAD));
    // Red is at 0,0, green at 1,0 and 0,1, blue at 1,1.
    half r=AT(0,0),g=AT(1,0),h=AT(0,1),b=AT(1,1);
    half around_red=AT(0,-2)+AT(0,2)+AT(-2,0)+AT(2,0),around_blue=AT(1,-1)+AT(1,3)+AT(-1,1)+AT(3,1);
    half3 red=half3(r,(4*r+2*(AT(0,-1)+h+AT(-1,0)+g)-around_red)/8,(6*r+2*(AT(-1,-1)+AT(1,-1)+AT(-1,1)+b)-1.5h*around_red)/8);
    half3 blue=half3((6*b+2*(r+AT(2,0)+AT(0,2)+AT(2,2))-1.5h*around_blue)/8,(4*b+2*(g+AT(1,2)+h+AT(2,1))-around_blue)/8,b);
    half corners=AT(0,-1)+AT(2,-1)+h+AT(2,1),across=AT(-1,0)+AT(3,0),down=AT(1,-2)+AT(1,2);         // Of the green on the red line
    half3 first=half3((5*g+4*(r+AT(2,0))-corners-across+0.5h*down)/8,g,(5*g+4*(AT(1,-1)+b)-corners-down+0.5h*across)/8);
    corners=AT(-1,0)+g+AT(-1,2)+AT(1,2); across=AT(-2,1)+AT(2,1); down=AT(0,-1)+AT(0,3);              // And of the one on the blue line
    half3 second=half3((5*h+4*(r+AT(0,2))-corners-down+0.5h*across)/8,h,(5*h+4*(AT(-1,1)+b)-corners-across+0.5h*down)/8);
    half4 v=half4(bright(red),bright(first),bright(second),bright(blue));
    // A place before the edge is not written: its number is far too large then
    light.write(half4(v.x),uint2(here));
    light.write(half4(v.y),uint2(here+int2(1,0)));
    light.write(half4(v.z),uint2(here+int2(0,1)));
    light.write(half4(v.w),uint2(here+1));
    half mean=dot(v,half4(0.25h));
    tint.write(half4((red+first+second+blue)*0.25h-mean,mean),at);
}

// ---- 3: less noise. Light keeps its edges, colour is smoothed further out --------------------
// One over how far two pixels may differ by noise alone at this light. More in brighter parts and at more gain.
static half4 strict(half4 light,float noise) { return rsqrt(max(light,0.0h)*half(0.0016f*(0.05f+noise))+half(0.00002f+0.0012f*noise*noise)); }
// Near enough to exp(-d*d)
static half4 fall(half4 d) { d=saturate(1-0.23h*d*d); d*=d; return d*d; }
static half fall(half d) { d=saturate(1-0.23h*d*d); d*=d; return d*d; }

// Four pixels at once
kernel void coral_light(texture2d<half,access::sample> from [[texture(0)]],texture2d<half,access::write> to [[texture(1)]],
                        constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    uint2 first=at*2;
    if (first.x>=p.width || first.y>=p.height) return;
    Six s=six(from,float2(first),1/float2(p.width,p.height));
#define FOUR(dx,dy) half4(AT(dx,dy),AT(1+dx,dy),AT(dx,1+dy),AT(1+dx,1+dy))
    half4 here=FOUR(0,0),side=0,corner=0,far=0,side_weight=0,corner_weight=0,far_weight=0,near8=0,k=strict(here,p.noise)*0.4h,v,w;
#define SIDE(sum,dx,dy) v=FOUR(dx,dy); w=fall((v-here)*k); sum+=v*w; sum##_weight+=w
    SIDE(side,-1,0); near8+=v; SIDE(side,1,0); near8+=v; SIDE(side,0,-1); near8+=v; SIDE(side,0,1); near8+=v;
    SIDE(corner,-1,-1); near8+=v; SIDE(corner,1,-1); near8+=v; SIDE(corner,-1,1); near8+=v; SIDE(corner,1,1); near8+=v;
    SIDE(far,-2,0); SIDE(far,2,0); SIDE(far,0,-2); SIDE(far,0,2);
#undef SIDE
#undef FOUR
    half4 calm=(here+0.8h*side+0.6h*corner+0.35h*far)/(1+0.8h*side_weight+0.6h*corner_weight+0.35h*far_weight);
    // In daylight nearly nothing is taken away.
    v=mix(here,calm,saturate(half(0.25f+2.5f*p.noise)));
    // A little more of what stands out from around it, as the lens has softened it, within limits
    half4 limit=0.25h*max(v,0.02h);
    v+=clamp((v-near8*0.125h)*half(p.sharp),-limit,limit);
    to.write(half4(v.x),first);
    to.write(half4(v.y),first+uint2(1,0));
    to.write(half4(v.z),first+uint2(0,1));
    to.write(half4(v.w),first+1);
}
// At half the size: that is all the colour a picture of iOS has. The light is the fourth number.
kernel void coral_tint(texture2d<half,access::sample> from [[texture(0)]],texture2d<half,access::write> to [[texture(1)]],
                       constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    float2 texel=1/float2(p.width/2+1,p.height/2+1),uv=(float2(at)+0.5f)*texel;
    if (any(uv>1)) return;
    half4 centre=from.sample(near,uv);
    half k=strict(centre.wwww,p.noise).x*half(1/3.5f),weight=1;
    half3 sum=centre.xyz;
    // Between the pixels each sample is the mean of four: with nine a wide part is seen.
    float2 far=texel*(p.noise>0.5f ? 3.5f : p.noise>0.15f ? 2.5f : 1.5f);
    for (int y=-1;y<=1;y++) for (int x=-1;x<=1;x++) {
        if (!x && !y) continue;
        half4 v=from.sample(near,uv+float2(x,y)*far);
        half w=fall((v.w-centre.w)*k)*(x && y ? 1.4h : 2.0h);
        sum+=v.xyz*w;
        weight+=w;
    }
    to.write(half4(sum/weight,1),at);
}

// ---- 4: the size iOS wants, its colours, its two planes ------------------------------------------
static half3 curve(half3 v)
{
    v=saturate(v);
    v=select(1.055h*pow(v,1/2.4h)-0.055h,12.92h*v,v<=0.0031308h);
    // A touch of contrast around the middle, nothing at the ends.
    return mix(v,v*v*(3-2*v),0.18h);
}
kernel void coral_show(texture2d<half,access::sample> light [[texture(0)]],texture2d<half,access::sample> tint [[texture(1)]],
                       texture2d<half,access::write> luma [[texture(2)]],texture2d<half,access::write> chroma [[texture(3)]],
                       constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    uint2 size=uint2(p.out_width,p.out_height);
    if (any(at*2>=size)) return;
    float2 step=float2(p.crop[2],p.crop[3])/float2(size),from=float2(p.crop[0],p.crop[1]),texel=1/float2(p.width,p.height);
    // One colour for four pixels, their own light for each
    float2 middle=from+(float2(p.turned ? size-2-at*2 : at*2)+1)*step;
    half3 colour=tint.sample(near,(middle+float2(p.bayer&1,p.bayer>>1))/2/float2(p.width/2+1,p.height/2+1)).xyz;
    // The matrix lets grey be grey, so the light goes through it as one number
    half3 row0=half3(p.ccm[0],p.ccm[1],p.ccm[2]),row1=half3(p.ccm[3],p.ccm[4],p.ccm[5]),row2=half3(p.ccm[6],p.ccm[7],p.ccm[8]);
    half3 grey=half3(dot(row0,1),dot(row1,1),dot(row2,1)),sum=0;
    colour=half3(dot(row0,colour),dot(row1,colour),dot(row2,colour));
    for (uint i=0;i<4;i++) {
        uint2 to=at*2+uint2(i&1,i>>1),of=p.turned ? size-1-to : to;
        half3 c=colour+grey*light.sample(near,(from+(float2(of)+0.5f)*step)*texel).x;
        // A colour too bright for the screen goes to white and does not turn into another one.
        half top=max3(c.x,c.y,c.z);
        if (top>1) c=mix(c/top,half3(1),saturate((top-1)*0.7h));
        c=curve(c);
        half y=dot(c,half3(0.299h,0.587h,0.114h));
        sum+=c;
        if (all(to<size)) luma.write(half4(p.video ? (y*219+16)/255 : y),to);
    }
    sum*=0.25h;
    half y=dot(sum,half3(0.299h,0.587h,0.114h));
    half2 cc=half2((sum.z-y)*0.564334h,(sum.x-y)*0.713267h)*(p.video ? half(224.0f/255) : 1.0h)+half(128.0f/255);
    chroma.write(half4(cc,0,0),at);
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
