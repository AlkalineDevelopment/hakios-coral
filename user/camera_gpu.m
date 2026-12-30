// SPDX-License-Identifier: MIT
// Runs camera.metal for the capture device (user/camera.patch calls it). A frame of the
// sensor is developed once and drawn in every size that is asked for, while the next one
// is read already. Whatever fails is said, and the processor draws the picture as before.
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurfaceRef.h>
#import <Metal/Metal.h>
#include <pthread.h>
#include "camera_isp.h"
#include "camera_metallib.h"            // Made of camera.metal by lab/display.sh
#include "camera_gpu.h"

struct picture {
    uint32_t width,height;
    float black,white,noise,wb[3],ccm[9],crop[4];
    uint32_t out_width,out_height,turned,video;
    float sharp;
    uint32_t shading;
    int32_t first;
    uint32_t rows,ring;
};
_Static_assert(sizeof(struct picture)==4*30,"as camera.metal has it");
enum { UNPACK, COLOURS, LIGHT, TINT, SHOW, SHOW_FOUR, SCALE, STEPS };
static NSString *const names[STEPS]={@"coral_unpack",@"coral_colours",@"coral_light",@"coral_tint",@"coral_show",@"coral_show_four",@"coral_scale"};

extern void hakios_camera_say(const char *format,...) __attribute__((format(printf,1,2)));
#define say hakios_camera_say

enum { MOVING, WHOLE, WIDE=2400 };      // WIDE: no moving picture has more across
enum { PAD=4 };                         // As camera.metal has it
// Lines of a band, and of the rings between the steps. Each step is some lines behind the one before,
// since it looks at lines below its own, and the last one needs some above. All rings together are to
// stay in the GPU's 2.5 MB of the system cache, with what comes and goes: 20 KB a line at 2016 across.
enum { BAND=64, WHOLE_BAND=32, BEGIN=-16 };
enum { ROOMS=2 };                       // One is drawn, one waits. More would only be older pictures
static struct {
    id<MTLDevice> device;
    id<MTLCommandQueue> queue;
    dispatch_queue_t give;
    id<MTLComputePipelineState> step[STEPS];
    id<MTLTexture> curve;
    // What is worked on: for the moving picture, and for a photograph of every pixel, four times as large
    struct canvas {
        id<MTLTexture> sensor,light,smooth,colour,tint;
        id<MTLTexture> sensor_four,light_four,smooth_four;      // The same memory, four pixels as one: for writing
        uint32_t width,height,ring;
        struct { id<MTLBuffer> memory; id<MTLTexture> words,grid; bool busy; } room[ROOMS];
        uint32_t room_stride,room_height;
    } canvas[2];
    bool tried,ready;
    unsigned failures;
    uint64_t pictures;
    double seconds,worked;
} gpu;
static pthread_mutex_t gpu_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gpu_free=PTHREAD_COND_INITIALIZER;

static bool gpu_start(void)
{
    if (gpu.tried) return gpu.ready;
    gpu.tried=true;
    NSError *error=nil;
    gpu.device=MTLCreateSystemDefaultDevice();
    if (!gpu.device) { say("GPU: NO METAL DEVICE, the processor draws the pictures"); return false; }
    dispatch_data_t data=dispatch_data_create(camera_metallib,camera_metallib_len,NULL,DISPATCH_DATA_DESTRUCTOR_DEFAULT);
    id<MTLLibrary> library=[gpu.device newLibraryWithData:data error:&error];
    if (!library) { say("GPU: NO LIBRARY: %s",error.localizedDescription.UTF8String); return false; }
    for (unsigned i=0;i<STEPS;i++) {
        id<MTLFunction> f=[library newFunctionWithName:names[i]];
        gpu.step[i]=f ? [gpu.device newComputePipelineStateWithFunction:f error:&error] : nil;
        if (!gpu.step[i]) { say("GPU: NO %s: %s",names[i].UTF8String,error ? error.localizedDescription.UTF8String : "not in the library"); return false; }
    }
    gpu.queue=[gpu.device newCommandQueue];
    // From light to what a screen is given: sRGB, with a touch of contrast around the middle and nothing at the ends
    enum { CURVE=1024 };
    __fp16 bent[CURVE];
    for (unsigned i=0;i<CURVE;i++) {
        float v=i/(CURVE-1.0f);
        v=v<=0.0031308f ? 12.92f*v : 1.055f*powf(v,1/2.4f)-0.055f;
        bent[i]=(__fp16)(v+0.18f*(v*v*(3-2*v)-v));
    }
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR16Float width:CURVE height:1 mipmapped:NO];
    d.usage=MTLTextureUsageShaderRead;
    d.storageMode=MTLStorageModeShared;
    gpu.curve=[gpu.device newTextureWithDescriptor:d];
    [gpu.curve replaceRegion:MTLRegionMake2D(0,0,CURVE,1) mipmapLevel:0 withBytes:bent bytesPerRow:sizeof(bent)];
    gpu.give=dispatch_queue_create("coral.camera.give",dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL,QOS_CLASS_USER_INTERACTIVE,0));
    gpu.ready=gpu.queue && gpu.give && gpu.curve;
    say("GPU: %s draws the pictures",gpu.device.name.UTF8String);
    return gpu.ready;
}
static id<MTLTexture> made(MTLPixelFormat format,uint32_t width,uint32_t height)
{
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:width height:height mipmapped:NO];
    d.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;
    d.storageMode=MTLStorageModePrivate;
    return [gpu.device newTextureWithDescriptor:d];
}
// One number for each pixel, and a second texture of the same memory with four of them in one
static id<MTLTexture> made_twice(uint32_t width,uint32_t height,id<MTLTexture> __strong *four)
{
    const NSUInteger row=(width*2+255)&~255u;
    id<MTLBuffer> memory=[gpu.device newBufferWithLength:row*height options:MTLResourceStorageModePrivate];
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:width/4 height:height mipmapped:NO];
    d.usage=MTLTextureUsageShaderWrite;
    d.storageMode=MTLStorageModePrivate;
    *four=[memory newTextureWithDescriptor:d offset:0 bytesPerRow:row];
    d.pixelFormat=MTLPixelFormatR16Float;
    d.width=width;
    d.usage=MTLTextureUsageShaderRead;
    return *four ? [memory newTextureWithDescriptor:d offset:0 bytesPerRow:row] : nil;
}
static bool gpu_textures(struct canvas *c,const struct hakios_camera_frame *f,uint32_t ring)
{
    if (c->width==f->width && c->height==f->height && c->ring>=ring) return true;
    c->width=0;
    c->sensor=made_twice(f->width+2*PAD,ring,&c->sensor_four);
    c->light=made_twice(f->width,ring,&c->light_four);
    c->smooth=made_twice(f->width,ring,&c->smooth_four);
    c->colour=made(MTLPixelFormatRGBA16Float,f->width/2,ring/2);
    c->tint=made(MTLPixelFormatRGBA16Float,f->width/2,ring/2);
    if (!c->sensor || !c->light || !c->smooth || !c->colour || !c->tint) { say("GPU: NO MEMORY for %ux%u",f->width,f->height); return false; }
    c->width=f->width;
    c->height=f->height;
    c->ring=ring;
    return true;
}
// Room for a frame, or -1. The memory is the GPU's: quick to write, very slow to read.
static int gpu_room(struct canvas *c,const struct hakios_camera_frame *f)
{
    // Lines as far apart as a texture of them needs
    const uint32_t stride=(f->stride+255)&~255u;
    for (;;) {
        unsigned i=0,busy=0;
        for (unsigned k=0;k<ROOMS;k++) busy+=c->room[k].busy;
        if (c->room_stride!=stride || c->room_height!=f->height) {
            if (busy) { pthread_cond_wait(&gpu_free,&gpu_lock); continue; }
            c->room_stride=0;
            for (unsigned k=0;k<ROOMS;k++) {
                c->room[k].memory=[gpu.device newBufferWithLength:(NSUInteger)stride*f->height options:MTLResourceStorageModeShared];
                MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Uint width:stride/4 height:f->height mipmapped:NO];
                d.usage=MTLTextureUsageShaderRead;
                d.storageMode=MTLStorageModeShared;
                c->room[k].words=[c->room[k].memory newTextureWithDescriptor:d offset:0 bytesPerRow:stride];
                d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:LSC_W height:LSC_H mipmapped:NO];
                d.usage=MTLTextureUsageShaderRead;
                d.storageMode=MTLStorageModeShared;
                c->room[k].grid=[gpu.device newTextureWithDescriptor:d];
                if (!c->room[k].words || !c->room[k].grid) { say("GPU: NO MEMORY for frames of %ux%u",f->width,f->height); return -1; }
            }
            c->room_stride=stride;
            c->room_height=f->height;
        }
        while (i<ROOMS && c->room[i].busy) i++;
        if (i<ROOMS) return (int)i;
        pthread_cond_wait(&gpu_free,&gpu_lock);
    }
}
static void gpu_fill(struct canvas *c,int room,const struct isp *isp,const struct hakios_camera_frame *f,const uint8_t *raw)
{
    uint8_t *to=c->room[room].memory.contents;
    for (uint32_t y=0;y<f->height;y++) memcpy(to+(size_t)y*c->room_stride,raw+(size_t)y*f->stride,f->stride);
    __fp16 grid[LSC_H][LSC_W][4];
    for (unsigned y=0;y<LSC_H;y++) for (unsigned x=0;x<LSC_W;x++) for (unsigned k=0;k<4;k++) grid[y][x][k]=k<3 ? (__fp16)isp->lsc.gain[k][y][x] : 1;
    [c->room[room].grid replaceRegion:MTLRegionMake2D(0,0,LSC_W,LSC_H) mipmapLevel:0 withBytes:grid bytesPerRow:sizeof(grid[0])];
}
static void go(id<MTLComputeCommandEncoder> e,unsigned step,uint32_t width,uint32_t height)
{
    [e setComputePipelineState:gpu.step[step]];
    [e dispatchThreadgroups:MTLSizeMake((width+7)/8,(height+7)/8,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];
}
// The part of the sensor that is shown, as camera_isp.c's crop() has it.
static void crop(const struct isp *isp,const struct hakios_camera_frame *f,uint32_t width,uint32_t height,float c[4])
{
    float zoom=isp->zoom<1 ? 1 : isp->zoom,w=f->width,h=f->height;
    if ((uint64_t)width*f->height>(uint64_t)height*f->width) h=w*height/width; else w=h*width/height;
    c[2]=w/zoom;
    c[3]=h/zoom;
    c[0]=(f->width-c[2])/2;
    c[1]=(f->height-c[3])/2;
}
// The pairs of a picture's lines whose middle comes from the sensor's lines FROM to TO
static void pairs(struct picture *p,float from,float to)
{
    const float step=p->crop[3]/p->out_height;
    p->rows=0;
    for (uint32_t n=0;n<(p->out_height+1)/2;n++) {
        const float y=p->crop[1]+(p->turned ? p->out_height-1.0f-2*n : 2*n+1.0f)*step;
        if (y<from || y>=to) continue;
        if (!p->rows++) p->first=(int32_t)n;
    }
}
static id<MTLTexture> plane(CVPixelBufferRef pb,size_t n,MTLPixelFormat format)
{
    IOSurfaceRef s=CVPixelBufferGetIOSurface(pb);
    if (!s) return nil;
    const size_t in_one=format!=MTLPixelFormatRGBA8Unorm ? 1 : n ? 2 : 4;
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:CVPixelBufferGetWidthOfPlane(pb,n)/in_one
                                                                              height:CVPixelBufferGetHeightOfPlane(pb,n) mipmapped:NO];
    d.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;
    return [gpu.device newTextureWithDescriptor:d iosurface:s plane:n];
}

bool coral_gpu_begin(const struct isp *isp,const struct hakios_camera_frame *f,const uint8_t *raw,CVPixelBufferRef const *pictures,unsigned count,
                     void (*done)(void *context,bool drawn),void *context)
{
    bool ok=false;
    if (f->format!=1 || f->bayer || f->width%4 || f->height%2 || f->stride%4 || !count) return false;
    for (unsigned i=0;i<count;i++) if (CVPixelBufferGetPlaneCount(pictures[i])!=2) return false;
    struct canvas *on=&gpu.canvas[f->width>WIDE ? WHOLE : MOVING];
    pthread_mutex_lock(&gpu_lock);
    @autoreleasepool {
        // What each picture shows, and how many of the sensor's lines one of its lines is at most
        float crops[4][4],span=0;
        for (unsigned i=0;i<count && i<4;i++) {
            const uint32_t high=(uint32_t)CVPixelBufferGetHeight(pictures[i]);
            crop(isp,f,(uint32_t)CVPixelBufferGetWidth(pictures[i]),high,crops[i]);
            span=fmaxf(span,ceilf(crops[i][3]/high));
        }
        const int band=on==&gpu.canvas[WHOLE] ? WHOLE_BAND : BAND,behind=15+(int)span;
        const uint32_t ring=(uint32_t)(band+behind+(int)span+8+15)&~15u;
        if (gpu.failures<3 && gpu_start() && gpu_textures(on,f,ring)) {
            const CFAbsoluteTime began=CFAbsoluteTimeGetCurrent();
            // Four frames made into one have the noise of a quarter of the gain
            const float gain=(f->gain_unity ? (float)f->gain/f->gain_unity*isp->digital : 1)/(isp->merged>1 ? isp->merged : 1);
            struct picture p={.width=f->width,.height=f->height,.black=f->black,.white=1023-f->black,
                .noise=gain<=1 ? 0 : gain>=32 ? 1 : log2f(gain)/5,.turned=isp->turned,.shading=isp->lsc.on};
            p.sharp=0.7f-0.5f*p.noise;
            memcpy(p.wb,isp->wb,sizeof(p.wb));
            for (unsigned i=0;i<9;i++) p.ccm[i]=isp->ccm[i/3][i%3]*isp->digital;
            const int room=gpu_room(on,f);
            if (room>=0) gpu_fill(on,room,isp,f,raw);
            id<MTLTexture> planes[8]={nil};
            bool all=room>=0 && count<=4,four[4];
            for (unsigned i=0;all && i<count;i++) {
                four[i]=CVPixelBufferGetWidth(pictures[i])%4==0;
                planes[i*2]=plane(pictures[i],0,four[i] ? MTLPixelFormatRGBA8Unorm : MTLPixelFormatR8Unorm);
                planes[i*2+1]=plane(pictures[i],1,four[i] ? MTLPixelFormatRGBA8Unorm : MTLPixelFormatRG8Unorm);
                all=planes[i*2] && planes[i*2+1];
            }
            id<MTLCommandBuffer> commands=all ? [gpu.queue commandBuffer] : nil;
            id<MTLComputeCommandEncoder> e=[commands computeCommandEncoder];
            if (e) {
                p.ring=on->ring;
                struct picture shown[4];
                for (unsigned i=0;i<count;i++) {
                    shown[i]=p;
                    shown[i].out_width=(uint32_t)CVPixelBufferGetWidth(pictures[i]);
                    shown[i].out_height=(uint32_t)CVPixelBufferGetHeight(pictures[i]);
                    shown[i].video=CVPixelBufferGetPixelFormatType(pictures[i])==kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
                    memcpy(shown[i].crop,crops[i],sizeof(crops[i]));
                }
                id<MTLTexture> const from[4][3]={
                    {on->sensor_four,on->room[room].words,on->room[room].grid},{on->sensor,on->light_four,on->colour},
                    {on->light,on->smooth_four,nil},{on->colour,on->tint,nil}};
                // How far each step is behind the first one, whose lines end at END
                static const int late[4]={0,2,4,10};
                for (int end=BEGIN+band,last=INT32_MIN;last<(int)f->height;end+=band) {
                    for (unsigned step=UNPACK;step<=TINT;step++) {
                        p.first=end-band-late[step];
                        [e setBytes:&p length:sizeof(p) atIndex:1];
                        for (unsigned i=0;i<3;i++) if (from[step][i]) [e setTexture:from[step][i] atIndex:i];
                        if (step==UNPACK) go(e,step,p.width/4+2,(uint32_t)band); else go(e,step,p.width/(step==TINT ? 2 : 4),(uint32_t)band/2);
                    }
                    [e setTexture:on->smooth atIndex:0];
                    [e setTexture:gpu.curve atIndex:4];
                    for (unsigned i=0;i<count;i++) {
                        pairs(&shown[i],last,end-behind);
                        if (!shown[i].rows) continue;
                        [e setBytes:&shown[i] length:sizeof(p) atIndex:1];
                        [e setTexture:planes[i*2] atIndex:2];
                        [e setTexture:planes[i*2+1] atIndex:3];
                        go(e,four[i] ? SHOW_FOUR : SHOW,four[i] ? shown[i].out_width/4 : (shown[i].out_width+1)/2,shown[i].rows);
                    }
                    last=end-behind;
                }
                [e endEncoding];
                on->room[room].busy=true;
                [commands addCompletedHandler:^(id<MTLCommandBuffer> c) {
                    const bool drawn=c.status==MTLCommandBufferStatusCompleted;
                    if (!drawn) say("GPU: A PICTURE FAILED: %s",c.error ? c.error.localizedDescription.UTF8String : "no reason given");
                    pthread_mutex_lock(&gpu_lock);
                    on->room[room].busy=false;
                    // The large one is needed once in a while.
                    if (on==&gpu.canvas[WHOLE] && !on->room[0].busy && !on->room[1].busy) *on=(struct canvas){0};
                    pthread_cond_broadcast(&gpu_free);
                    gpu.failures=drawn ? 0 : gpu.failures+1;
                    if (gpu.failures==3) say("GPU: GIVEN UP after three failures, the processor draws the pictures");
                    gpu.seconds+=CFAbsoluteTimeGetCurrent()-began;
                    gpu.worked+=c.GPUEndTime-c.GPUStartTime;
                    if (++gpu.pictures%300==0) {
                        say("GPU: %.1f ms a frame of work, %.1f until it is there",gpu.worked/300*1000,gpu.seconds/300*1000);
                        gpu.seconds=gpu.worked=0;
                    }
                    pthread_mutex_unlock(&gpu_lock);
                    dispatch_async(gpu.give,^{ done(context,drawn); });
                }];
                [commands commit];
                ok=true;
            } else {
                say("GPU: NO WAY INTO a picture of %zux%zu",CVPixelBufferGetWidth(pictures[0]),CVPixelBufferGetHeight(pictures[0]));
                if (++gpu.failures==3) say("GPU: GIVEN UP after three failures, the processor draws the pictures");
            }
        }
    }
    pthread_mutex_unlock(&gpu_lock);
    return ok;
}

struct scale { float from[2],across[2],down[2]; uint32_t width,height,out_width,out_height; float scale_y,add_y,scale_c; };
static bool two_planes(OSType format,bool *video)
{
    *video=format==kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
    return *video || format==kCVPixelFormatType_420YpCbCr8BiPlanarFullRange;
}
// The corner and the sides of the new picture in the old one, for a part of it turned clockwise
// by quarters and then mirrored
static void sides(struct scale *s,const float c[4],unsigned quarters,bool across,bool down)
{
    const float x=c[0],y=c[1],w=c[2],h=c[3];
    const float all[4][6]={{x,y,w,0,0,h},{x,y+h,0,-h,w,0},{x+w,y+h,-w,0,0,-h},{x+w,y,0,h,-w,0}};
    memcpy(s->from,all[quarters&3],sizeof(all[0]));
    for (unsigned i=0;i<2;i++) {
        if (across) { s->from[i]+=s->across[i]; s->across[i]=-s->across[i]; }
        if (down) { s->from[i]+=s->down[i]; s->down[i]=-s->down[i]; }
    }
}
_Static_assert(offsetof(struct scale,width)==24,"six numbers on end");
bool coral_gpu_scale(CVPixelBufferRef from,CVPixelBufferRef to,const float crop[4],unsigned quarters,bool across,bool down)
{
    bool ok=false,from_video,to_video;
    if (!two_planes(CVPixelBufferGetPixelFormatType(from),&from_video) || !two_planes(CVPixelBufferGetPixelFormatType(to),&to_video)) return false;
    @autoreleasepool {
        id<MTLCommandBuffer> commands=nil;
        pthread_mutex_lock(&gpu_lock);
        if (gpu.failures<3 && gpu_start()) {
            struct scale s={.width=(uint32_t)CVPixelBufferGetWidth(from),.height=(uint32_t)CVPixelBufferGetHeight(from),
                .out_width=(uint32_t)CVPixelBufferGetWidth(to),.out_height=(uint32_t)CVPixelBufferGetHeight(to),.scale_y=1,.scale_c=1};
            sides(&s,crop,quarters,across,down);
            if (from_video && !to_video) { s.scale_y=255.0f/219; s.add_y=-16.0f/219; s.scale_c=255.0f/224; }
            if (!from_video && to_video) { s.scale_y=219.0f/255; s.add_y=16.0f/255; s.scale_c=224.0f/255; }
            id<MTLTexture> t[4]={plane(from,0,MTLPixelFormatR8Unorm),plane(from,1,MTLPixelFormatRG8Unorm),plane(to,0,MTLPixelFormatR8Unorm),plane(to,1,MTLPixelFormatRG8Unorm)};
            if (t[0] && t[1] && t[2] && t[3]) {
                commands=[gpu.queue commandBuffer];
                id<MTLComputeCommandEncoder> e=[commands computeCommandEncoder];
                [e setBytes:&s length:sizeof(s) atIndex:1];
                for (unsigned i=0;i<4;i++) [e setTexture:t[i] atIndex:i];
                go(e,SCALE,(s.out_width+1)/2,(s.out_height+1)/2);
                [e endEncoding];
                [commands commit];
            }
        }
        pthread_mutex_unlock(&gpu_lock);
        [commands waitUntilCompleted];
        ok=commands && commands.status==MTLCommandBufferStatusCompleted;
    }
    return ok;
}

struct waiting { dispatch_semaphore_t there; bool drawn; };
static void there(void *context,bool drawn)
{
    struct waiting *w=context;
    w->drawn=drawn;
    dispatch_semaphore_signal(w->there);
}
void coral_gpu_wait(void)
{
    pthread_mutex_lock(&gpu_lock);
    while (gpu.ready && gpu.canvas[MOVING].room[0].busy && gpu.canvas[MOVING].room[1].busy) pthread_cond_wait(&gpu_free,&gpu_lock);
    pthread_mutex_unlock(&gpu_lock);
}
bool coral_gpu_draw(const struct isp *isp,const struct hakios_camera_frame *f,const uint8_t *raw,CVPixelBufferRef picture)
{
    struct waiting w={.there=dispatch_semaphore_create(0)};
    if (!coral_gpu_begin(isp,f,raw,&picture,1,there,&w)) return false;
    dispatch_semaphore_wait(w.there,DISPATCH_TIME_FOREVER);
    return w.drawn;
}
