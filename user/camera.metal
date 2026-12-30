// SPDX-License-Identifier: MIT
// The cameras' pictures on the GPU: from the sensor's packed numbers to what iOS shows
// and keeps. The numbers come from HakiOS's camera_isp.c and the phone's own tuning.
// user/camera_gpu.m runs it, tools/camera_try.m does the same on a Mac.
#include <metal_stdlib>
using namespace metal;

// Only words of four bytes, laid out the same in C.
struct Picture {
    uint width,height,bayer;            // The sensor's picture and where red is
    float black,white,digital,noise;    // noise: 0 in daylight, 1 at the sensor's most gain
    float wb[3];
    float ccm[9];
    float crop[4];                      // x, y, width, height of the part that is shown, in pixels
    uint out_width,out_height,turned,video;
    float sharp;
    uint shading;
};
constant float GRID_W=17,GRID_H=13;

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
    if (at.x*4>=p.width || at.y>=p.height) return;
    int x=int(at.x),y=int(at.y);
    float4 v=four(raw,p,x,y),before=four(raw,p,x-1,y),after=four(raw,p,x+1,y),above=four(raw,p,x,y-2),below=four(raw,p,x,y+2);
    // A pixel far brighter or darker than the four next to it in its colour is a bad one.
    float4 left=float4(before.zw,v.xy),right=float4(v.zw,after.xy);
    float4 most=max(max(left,right),max(above,below)),least=min(min(left,right),min(above,below));
    float room=12+60*p.noise;
    v=clamp(v,least*0.7f-room,most*1.3f+room);
    // The grid's outer points lie on the picture's edge.
    constexpr sampler smooth(coord::normalized,address::clamp_to_edge,filter::linear);
    float2 g=float2(at.x*4+1.5f,at.y)/float2(p.width-1,p.height-1)*float2(GRID_W-1,GRID_H-1)+0.5f;
    float4 light=p.shading ? grid.sample(smooth,g/float2(GRID_W,GRID_H)) : float4(1);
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
    float here=from.read(at).x,sum=here,weight=1,near=0,k=1/(2.5f*spread(here,p.noise));
    for (uint i=0;i<12;i++) {
        float v=from.read(uint2(clamp(int2(at)+around[i],int2(0),most))).x,d=(v-here)*k;
        float w=(i<4 ? 0.8f : i<8 ? 0.6f : 0.35f)*exp(-d*d);
        sum+=v*w;
        weight+=w;
        if (i<8) near+=v;
    }
    // In daylight nearly nothing is taken away.
    float v=mix(here,sum/weight,saturate(0.25f+2.5f*p.noise));
    // A little more of what stands out from around it, as the lens has softened it, within limits
    float limit=0.25f*max(v,0.02f);
    to.write(float4(v+clamp((v-near*0.125f)*p.sharp,-limit,limit)),at);
}
// At half the size: that is all the colour a picture of iOS has. The light is the fourth number.
kernel void coral_tint(texture2d<float,access::sample> from [[texture(0)]],texture2d<float,access::write> to [[texture(1)]],
                       constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    constexpr sampler smooth(coord::normalized,address::clamp_to_edge,filter::linear);
    float2 texel=1/float2(p.width/2+1,p.height/2+1),uv=(float2(at)+0.5f)*texel;
    if (any(uv>1)) return;
    float4 centre=from.sample(smooth,uv);
    float k=1/(3.5f*spread(centre.w,p.noise)),weight=1;
    float3 sum=centre.xyz;
    // Between the pixels each sample is the mean of four: with nine a wide part is seen.
    float2 far=texel*(p.noise>0.5f ? 3.5f : p.noise>0.15f ? 2.5f : 1.5f);
    for (int y=-1;y<=1;y++) for (int x=-1;x<=1;x++) {
        if (!x && !y) continue;
        float4 v=from.sample(smooth,uv+float2(x,y)*far);
        float d=(v.w-centre.w)*k,w=exp(-d*d)*(x && y ? 1.4f : 2.0f);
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
kernel void coral_show(texture2d<float,access::sample> light [[texture(0)]],texture2d<float,access::sample> tint [[texture(1)]],
                       texture2d<float,access::write> luma [[texture(2)]],texture2d<float,access::write> chroma [[texture(3)]],
                       constant Picture &p [[buffer(1)]],uint2 at [[thread_position_in_grid]])
{
    constexpr sampler smooth(coord::normalized,address::clamp_to_edge,filter::linear);
    uint2 size=uint2(p.out_width,p.out_height);
    if (any(at*2>=size)) return;
    float2 step=float2(p.crop[2],p.crop[3])/float2(size),from=float2(p.crop[0],p.crop[1]),texel=1/float2(p.width,p.height);
    // One colour for four pixels, their own light for each
    float2 middle=from+(float2(p.turned ? size-2-at*2 : at*2)+1)*step;
    float3 colour=tint.sample(smooth,(middle+float2(p.bayer&1,p.bayer>>1))/2/float2(p.width/2+1,p.height/2+1)).xyz;
    float3x3 matrix=float3x3(float3(p.ccm[0],p.ccm[3],p.ccm[6]),float3(p.ccm[1],p.ccm[4],p.ccm[7]),float3(p.ccm[2],p.ccm[5],p.ccm[8]))*p.digital;
    float3 sum=0;
    for (uint i=0;i<4;i++) {
        uint2 to=at*2+uint2(i&1,i>>1),of=p.turned ? size-1-to : to;
        float3 c=matrix*(colour+light.sample(smooth,(from+(float2(of)+0.5f)*step)*texel).x);
        // A colour too bright for the screen goes to white and does not turn into another one.
        float top=max3(c.x,c.y,c.z);
        if (top>1) c=mix(c/top,float3(1),saturate((top-1)*0.7f));
        c=float3(curve(c.x),curve(c.y),curve(c.z));
        float y=dot(c,float3(0.299f,0.587f,0.114f));
        sum+=c;
        if (all(to<size)) luma.write(float4(p.video ? (y*219+16)/255 : y),to);
    }
    sum*=0.25f;
    float y=dot(sum,float3(0.299f,0.587f,0.114f));
    float2 cc=float2((sum.z-y)*0.564334f,(sum.x-y)*0.713267f)*(p.video ? 224.0f/255 : 1)+128.0f/255;
    chroma.write(float4(cc,0,0),at);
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
