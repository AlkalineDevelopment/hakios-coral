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
    uint32_t width,height,words,bayer;
    float black,white,digital,noise,wb[3],ccm[9],crop[4];
    uint32_t out_width,out_height,turned,video;
    float sharp;
    uint32_t shading;
};
_Static_assert(sizeof(struct picture)==4*30,"as camera.metal has it");
enum { UNPACK, COLOURS, LIGHT, TINT, SHOW, STEPS };
static NSString *const names[STEPS]={@"coral_unpack",@"coral_colours",@"coral_light",@"coral_tint",@"coral_show"};

extern void hakios_camera_say(const char *format,...) __attribute__((format(printf,1,2)));
#define say hakios_camera_say

enum { ROOMS=2 };                       // One is drawn, one waits. More would only be older pictures
static struct {
    id<MTLDevice> device;
    id<MTLCommandQueue> queue;
    dispatch_queue_t give;
    id<MTLComputePipelineState> step[STEPS];
    id<MTLTexture> sensor,light,smooth,colour,tint;
    uint32_t width,height;
    struct { id<MTLBuffer> memory; bool busy; } room[ROOMS];
    size_t room_bytes;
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
    gpu.give=dispatch_queue_create("coral.camera.give",dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL,QOS_CLASS_USER_INTERACTIVE,0));
    gpu.ready=gpu.queue && gpu.give;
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
static bool gpu_textures(const struct hakios_camera_frame *f)
{
    if (gpu.width==f->width && gpu.height==f->height) return true;
    gpu.width=0;
    gpu.sensor=made(MTLPixelFormatR16Float,f->width,f->height);
    gpu.light=made(MTLPixelFormatR16Float,f->width,f->height);
    gpu.smooth=made(MTLPixelFormatR16Float,f->width,f->height);
    gpu.colour=made(MTLPixelFormatRGBA16Float,f->width/2+1,f->height/2+1);
    gpu.tint=made(MTLPixelFormatRGBA16Float,f->width/2+1,f->height/2+1);
    if (!gpu.sensor || !gpu.light || !gpu.smooth || !gpu.colour || !gpu.tint) { say("GPU: NO MEMORY for %ux%u",f->width,f->height); return false; }
    gpu.width=f->width;
    gpu.height=f->height;
    return true;
}
// Room for a frame, or -1. The memory is the GPU's: quick to write, very slow to read.
static int gpu_room(size_t bytes)
{
    for (;;) {
        unsigned i=0,busy=0;
        for (unsigned k=0;k<ROOMS;k++) busy+=gpu.room[k].busy;
        if (gpu.room_bytes!=bytes) {
            if (busy) { pthread_cond_wait(&gpu_free,&gpu_lock); continue; }
            // Some bytes more: the last pixels are read with the word behind them.
            for (unsigned k=0;k<ROOMS;k++) gpu.room[k].memory=[gpu.device newBufferWithLength:bytes+16 options:MTLResourceStorageModeShared];
            gpu.room_bytes=gpu.room[ROOMS-1].memory ? bytes : 0;
            if (!gpu.room_bytes) return -1;
        }
        while (i<ROOMS && gpu.room[i].busy) i++;
        if (i<ROOMS) return (int)i;
        pthread_cond_wait(&gpu_free,&gpu_lock);
    }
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
static id<MTLTexture> plane(CVPixelBufferRef pb,size_t n,MTLPixelFormat format)
{
    IOSurfaceRef s=CVPixelBufferGetIOSurface(pb);
    if (!s) return nil;
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:CVPixelBufferGetWidthOfPlane(pb,n)
                                                                              height:CVPixelBufferGetHeightOfPlane(pb,n) mipmapped:NO];
    d.usage=MTLTextureUsageShaderWrite;
    return [gpu.device newTextureWithDescriptor:d iosurface:s plane:n];
}

#if CORAL_BENCH
// Every step and some simple things, each by itself four times over, in milliseconds a time. The
// textures hold the last frame. Nothing is shown of it.
static void bench(struct picture p)
{
    static const char *const simple[]={"b_fill","b_copy","b_copy_half","b_quad","b_read13","b_read13_half","b_gather4","b_sample9","b_multiply64","b_multiply64_half","b_exp12"};
    static const char *const steps[STEPS]={"unpack","colours","light","tint","show"};
    enum { SIMPLE=sizeof(simple)/sizeof(simple[0]) };
    dispatch_data_t data=dispatch_data_create(camera_metallib,camera_metallib_len,NULL,DISPATCH_DATA_DESTRUCTOR_DEFAULT);
    id<MTLLibrary> library=[gpu.device newLibraryWithData:data error:NULL];
    id<MTLTexture> narrow=made(MTLPixelFormatR8Unorm,p.width,p.height),two=made(MTLPixelFormatRG8Unorm,p.width/2,p.height/2);
    float grid[3*17*13];
    char line[200]="";
    for (unsigned i=0;i<3*17*13;i++) grid[i]=1;
    for (unsigned i=0;i<SIMPLE+STEPS+1;i++) {
        const int step=(int)i-SIMPLE;
        id<MTLFunction> f=i<SIMPLE ? [library newFunctionWithName:@(simple[i])] : nil;
        id<MTLComputePipelineState> state=i<SIMPLE ? (f ? [gpu.device newComputePipelineStateWithFunction:f error:NULL] : nil) : step<STEPS ? gpu.step[step] : gpu.step[UNPACK];
        if (!state) { say("bench: no %s",i<SIMPLE ? simple[i] : "step"); continue; }
        id<MTLCommandBuffer> c=[gpu.queue commandBuffer];
        id<MTLComputeCommandEncoder> e=[c computeCommandEncoder];
        [e setComputePipelineState:state];
        [e setBytes:&p length:sizeof(p) atIndex:1];
        [e setBuffer:gpu.room[0].memory offset:0 atIndex:0];
        [e setBytes:grid length:sizeof(grid) atIndex:2];
        uint32_t w=p.width,h=p.height;
        if (i<SIMPLE) {
            [e setTexture:gpu.light atIndex:0];
            [e setTexture:i ? gpu.smooth : narrow atIndex:1];
            if (!strcmp(simple[i],"b_quad")) { w/=2; h/=2; }
        } else if (step==UNPACK || step==STEPS) { [e setTexture:gpu.sensor atIndex:0]; w/=4; if (step==STEPS) w=h=8; }
        else if (step==COLOURS) { [e setTexture:gpu.sensor atIndex:0]; [e setTexture:gpu.light atIndex:1]; [e setTexture:gpu.colour atIndex:2]; w=w/2+1; h=h/2+1; }
        else if (step==LIGHT) { [e setTexture:gpu.light atIndex:0]; [e setTexture:gpu.smooth atIndex:1]; }
        else if (step==TINT) { [e setTexture:gpu.colour atIndex:0]; [e setTexture:gpu.tint atIndex:1]; w=w/2+1; h=h/2+1; }
        else { [e setTexture:gpu.smooth atIndex:0]; [e setTexture:gpu.tint atIndex:1]; [e setTexture:narrow atIndex:2]; [e setTexture:two atIndex:3]; p.out_width=w; p.out_height=h; p.crop[0]=p.crop[1]=0; p.crop[2]=w; p.crop[3]=h; [e setBytes:&p length:sizeof(p) atIndex:1]; w/=2; h/=2; }
        for (unsigned k=0;k<4;k++) [e dispatchThreadgroups:MTLSizeMake((w+7)/8,(h+7)/8,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];
        [e endEncoding];
        [c commit];
        [c waitUntilCompleted];
        snprintf(line+strlen(line),sizeof(line)-strlen(line)," %s %.2f",i<SIMPLE ? simple[i]+2 : step<STEPS ? steps[step] : "nothing",(c.GPUEndTime-c.GPUStartTime)*250);
        if (i%6==5 || i==SIMPLE+STEPS) { say("bench:%s",line); line[0]=0; }
    }
}
#endif
bool coral_gpu_begin(const struct isp *isp,const struct hakios_camera_frame *f,const uint8_t *raw,CVPixelBufferRef const *pictures,unsigned count,
                     void (*done)(void *context,bool drawn),void *context)
{
    bool ok=false;
    if (f->format!=1 || f->width%4 || f->height%2 || f->stride%4 || !count) return false;
    for (unsigned i=0;i<count;i++) if (CVPixelBufferGetPlaneCount(pictures[i])!=2) return false;
    pthread_mutex_lock(&gpu_lock);
    @autoreleasepool {
        if (gpu.failures<3 && gpu_start() && gpu_textures(f)) {
            const CFAbsoluteTime began=CFAbsoluteTimeGetCurrent();
            const float gain=f->gain_unity ? (float)f->gain/f->gain_unity*isp->digital : 1;
            struct picture p={.width=f->width,.height=f->height,.words=f->stride/4,.bayer=f->bayer,.black=f->black,.white=1023-f->black,
                .digital=isp->digital,.noise=gain<=1 ? 0 : gain>=32 ? 1 : log2f(gain)/5,.turned=isp->turned,.shading=isp->lsc.on};
            p.sharp=0.7f-0.5f*p.noise;
            memcpy(p.wb,isp->wb,sizeof(p.wb));
            memcpy(p.ccm,isp->ccm,sizeof(p.ccm));
            const size_t bytes=(size_t)f->stride*f->height;
            const int room=gpu_room(bytes);
            id<MTLBuffer> memory=room>=0 ? gpu.room[room].memory : nil;
            if (memory) memcpy(memory.contents,raw,bytes);
            id<MTLTexture> planes[8]={nil};
            bool all=memory && count<=4;
            for (unsigned i=0;all && i<count;i++) {
                planes[i*2]=plane(pictures[i],0,MTLPixelFormatR8Unorm);
                planes[i*2+1]=plane(pictures[i],1,MTLPixelFormatRG8Unorm);
                all=planes[i*2] && planes[i*2+1];
            }
            id<MTLCommandBuffer> commands=all ? [gpu.queue commandBuffer] : nil;
            id<MTLComputeCommandEncoder> e=[commands computeCommandEncoder];
            if (e) {
                [e setBytes:&p length:sizeof(p) atIndex:1];
                [e setBuffer:memory offset:0 atIndex:0];
                [e setBytes:isp->lsc.gain length:sizeof(isp->lsc.gain) atIndex:2];
                [e setTexture:gpu.sensor atIndex:0];
                go(e,UNPACK,p.width/4,p.height);
                [e setTexture:gpu.light atIndex:1];
                [e setTexture:gpu.colour atIndex:2];
                go(e,COLOURS,p.width/2+1,p.height/2+1);
                [e setTexture:gpu.light atIndex:0];
                [e setTexture:gpu.smooth atIndex:1];
                go(e,LIGHT,p.width,p.height);
                [e setTexture:gpu.colour atIndex:0];
                [e setTexture:gpu.tint atIndex:1];
                go(e,TINT,p.width/2+1,p.height/2+1);
                [e setTexture:gpu.smooth atIndex:0];
                for (unsigned i=0;i<count;i++) {
                    p.out_width=(uint32_t)CVPixelBufferGetWidth(pictures[i]);
                    p.out_height=(uint32_t)CVPixelBufferGetHeight(pictures[i]);
                    p.video=CVPixelBufferGetPixelFormatType(pictures[i])==kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
                    crop(isp,f,p.out_width,p.out_height,p.crop);
                    [e setBytes:&p length:sizeof(p) atIndex:1];
                    [e setTexture:planes[i*2] atIndex:2];
                    [e setTexture:planes[i*2+1] atIndex:3];
                    go(e,SHOW,(p.out_width+1)/2,(p.out_height+1)/2);
                }
                [e endEncoding];
                gpu.room[room].busy=true;
                [commands addCompletedHandler:^(id<MTLCommandBuffer> c) {
                    const bool drawn=c.status==MTLCommandBufferStatusCompleted;
                    if (!drawn) say("GPU: A PICTURE FAILED: %s",c.error ? c.error.localizedDescription.UTF8String : "no reason given");
                    pthread_mutex_lock(&gpu_lock);
                    gpu.room[room].busy=false;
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
#if CORAL_BENCH
                static unsigned benched;
                if (++benched==120) { struct picture q=p; dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{ @autoreleasepool { bench(q); } }); }
#endif
            } else {
                say("GPU: NO WAY INTO a picture of %zux%zu",CVPixelBufferGetWidth(pictures[0]),CVPixelBufferGetHeight(pictures[0]));
                if (++gpu.failures==3) say("GPU: GIVEN UP after three failures, the processor draws the pictures");
            }
        }
    }
    pthread_mutex_unlock(&gpu_lock);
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
    while (gpu.ready && gpu.room[0].busy && gpu.room[1].busy) pthread_cond_wait(&gpu_free,&gpu_lock);
    pthread_mutex_unlock(&gpu_lock);
}
bool coral_gpu_draw(const struct isp *isp,const struct hakios_camera_frame *f,const uint8_t *raw,CVPixelBufferRef picture)
{
    struct waiting w={.there=dispatch_semaphore_create(0)};
    if (!coral_gpu_begin(isp,f,raw,&picture,1,there,&w)) return false;
    dispatch_semaphore_wait(w.there,DISPATCH_TIME_FOREVER);
    return w.drawn;
}
