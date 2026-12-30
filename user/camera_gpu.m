// SPDX-License-Identifier: MIT
// Runs camera.metal for the capture device (user/camera.patch calls it). One frame of
// the sensor is developed once and shown in every size that is asked for. Whatever
// fails is said, and the processor draws the picture as before.
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurfaceRef.h>
#import <Metal/Metal.h>
#include <pthread.h>
#include "camera_isp.h"
#include "camera_metallib.h"            // Made from camera.metal by lab/display.sh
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

static struct {
    id<MTLDevice> device;
    id<MTLCommandQueue> queue;
    id<MTLComputePipelineState> step[STEPS];
    id<MTLBuffer> raw,grid;
    id<MTLTexture> sensor,colours,light,tint;
    uint32_t width,height,stride;
    // Which frame the textures hold
    uint64_t sequence,time;
    uint32_t chip;
    bool tried,ready;
    unsigned failures;
    double seconds;
    uint64_t pictures;
} gpu;
static pthread_mutex_t gpu_lock=PTHREAD_MUTEX_INITIALIZER;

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
    gpu.grid=[gpu.device newBufferWithLength:sizeof(((struct isp_lsc *)0)->gain) options:MTLResourceStorageModeShared];
    gpu.ready=gpu.queue && gpu.grid;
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
static bool gpu_room(const struct hakios_camera_frame *f)
{
    if (gpu.width==f->width && gpu.height==f->height && gpu.stride==f->stride) return true;
    gpu.width=0;
    gpu.sequence=0;
    // One word more: the last pixels are read with the word behind them.
    gpu.raw=[gpu.device newBufferWithLength:(NSUInteger)f->stride*f->height+16 options:MTLResourceStorageModeShared];
    gpu.sensor=made(MTLPixelFormatR16Float,f->width,f->height);
    gpu.colours=made(MTLPixelFormatRGBA16Float,f->width,f->height);
    gpu.light=made(MTLPixelFormatR16Float,f->width,f->height);
    gpu.tint=made(MTLPixelFormatRGBA16Float,f->width/2,f->height/2);
    if (!gpu.raw || !gpu.sensor || !gpu.colours || !gpu.light || !gpu.tint) { say("GPU: NO MEMORY for %ux%u",f->width,f->height); return false; }
    gpu.width=f->width;
    gpu.height=f->height;
    gpu.stride=f->stride;
    return true;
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

bool coral_gpu_draw(const struct isp *isp,const struct hakios_camera_frame *f,const uint8_t *raw,CVPixelBufferRef pb,bool video)
{
    bool ok=false;
    if (f->format!=1 || f->width%4 || f->height%2 || f->stride%4 || CVPixelBufferGetPlaneCount(pb)!=2) return false;
    pthread_mutex_lock(&gpu_lock);
    @autoreleasepool {
        if (gpu.failures<3 && gpu_start() && gpu_room(f)) {
            CFAbsoluteTime began=CFAbsoluteTimeGetCurrent();
            const float gain=f->gain_unity ? (float)f->gain/f->gain_unity*isp->digital : 1;
            struct picture p={.width=f->width,.height=f->height,.words=f->stride/4,.bayer=f->bayer,.black=f->black,.white=1023-f->black,
                .digital=isp->digital,.noise=gain<=1 ? 0 : gain>=32 ? 1 : log2f(gain)/5,.out_width=(uint32_t)CVPixelBufferGetWidth(pb),
                .out_height=(uint32_t)CVPixelBufferGetHeight(pb),.turned=isp->turned,.video=video,.shading=isp->lsc.on};
            p.sharp=0.7f-0.5f*p.noise;
            memcpy(p.wb,isp->wb,sizeof(p.wb));
            memcpy(p.ccm,isp->ccm,sizeof(p.ccm));
            crop(isp,f,p.out_width,p.out_height,p.crop);
            const bool fresh=gpu.sequence!=f->sequence || gpu.time!=f->time || gpu.chip!=f->sensor;
            if (fresh) {
                memcpy(gpu.raw.contents,raw,(size_t)f->stride*f->height);
                memcpy(gpu.grid.contents,isp->lsc.gain,sizeof(isp->lsc.gain));
            }
            id<MTLTexture> y=plane(pb,0,MTLPixelFormatR8Unorm),uv=plane(pb,1,MTLPixelFormatRG8Unorm);
            id<MTLCommandBuffer> commands=y && uv ? [gpu.queue commandBuffer] : nil;
            id<MTLComputeCommandEncoder> e=[commands computeCommandEncoder];
            if (e) {
                [e setBytes:&p length:sizeof(p) atIndex:1];
                if (fresh) {
                    [e setBuffer:gpu.raw offset:0 atIndex:0];
                    [e setBuffer:gpu.grid offset:0 atIndex:2];
                    [e setTexture:gpu.sensor atIndex:0];
                    go(e,UNPACK,p.width/4,p.height);
                    [e setTexture:gpu.colours atIndex:1];
                    go(e,COLOURS,p.width,p.height);
                    [e setTexture:gpu.colours atIndex:0];
                    [e setTexture:gpu.light atIndex:1];
                    go(e,LIGHT,p.width,p.height);
                    [e setTexture:gpu.tint atIndex:1];
                    go(e,TINT,p.width/2,p.height/2);
                }
                [e setTexture:gpu.light atIndex:0];
                [e setTexture:gpu.tint atIndex:1];
                [e setTexture:y atIndex:2];
                [e setTexture:uv atIndex:3];
                go(e,SHOW,(p.out_width+1)/2,(p.out_height+1)/2);
                [e endEncoding];
                [commands commit];
                [commands waitUntilCompleted];
                ok=commands.status==MTLCommandBufferStatusCompleted;
                if (!ok) say("GPU: A PICTURE FAILED: %s",commands.error ? commands.error.localizedDescription.UTF8String : "no reason given");
            } else say("GPU: NO WAY INTO a %ux%u picture",p.out_width,p.out_height);
            if (ok) {
                gpu.sequence=f->sequence;
                gpu.time=f->time;
                gpu.chip=f->sensor;
                gpu.failures=0;
                gpu.seconds+=CFAbsoluteTimeGetCurrent()-began;
                if (++gpu.pictures%600==0) { say("GPU: %.1f ms a picture",gpu.seconds/600*1000); gpu.seconds=0; }
            } else if (++gpu.failures==3) say("GPU: GIVEN UP after three failures, the processor draws the pictures");
        }
    }
    pthread_mutex_unlock(&gpu_lock);
    return ok;
}
