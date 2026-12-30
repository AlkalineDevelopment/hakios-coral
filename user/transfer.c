// SPDX-License-Identifier: MIT
// VideoToolbox's picture transfer in cameracaptured. An iPhone has hardware for it. Without,
// VideoToolbox has a shader for every case there is, and the one behind the camera's preview took
// the Adreno 640 50 ms for each picture. Plain scaling is done here (camera_gpu.m); all
// else goes on to VideoToolbox.
#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>
#include "camera_gpu.h"

extern void hakios_camera_say(const char *format,...) __attribute__((format(printf,1,2)));

static bool number(CFDictionaryRef d,CFStringRef key,float *to)
{
    CFTypeRef v=CFDictionaryGetValue(d,key);
    return v && CFGetTypeID(v)==CFNumberGetTypeID() && CFNumberGetValue(v,kCFNumberFloatType,to);
}
// The part of the source that is taken: all of it unless the session says otherwise. False: something not known here.
static bool source_part(VTPixelTransferSessionRef session,CVPixelBufferRef from,float part[4])
{
    CFTypeRef v=NULL;
    part[0]=part[1]=0;
    part[2]=CVPixelBufferGetWidth(from);
    part[3]=CVPixelBufferGetHeight(from);
    (void)VTSessionCopyProperty(session,CFSTR("SourceCropRectangle"),NULL,&v);
    if (!v) return true;
    bool known=CFGetTypeID(v)==CFDictionaryGetTypeID();
    float r[4];
    if (known) known=number(v,CFSTR("X"),&r[0]) && number(v,CFSTR("Y"),&r[1]) && number(v,CFSTR("Width"),&r[2]) && number(v,CFSTR("Height"),&r[3]);
    CFRelease(v);
    if (!known) return false;
    // An empty one is none.
    if (r[2]<1 || r[3]<1) return true;
    if (r[0]<0 || r[1]<0 || r[0]+r[2]>part[2]+0.5f || r[1]+r[3]>part[3]+0.5f) return false;
    for (unsigned i=0;i<4;i++) part[i]=r[i];
    return true;
}
// Only the whole of the destination is filled here: no bars and no trimming.
static bool plain(VTPixelTransferSessionRef session)
{
    CFTypeRef v=NULL;
    (void)VTSessionCopyProperty(session,kVTPixelTransferPropertyKey_ScalingMode,NULL,&v);
    bool ok=!v || CFEqual(v,kVTScalingMode_Normal);
    if (v) CFRelease(v);
    return ok;
}
static void told(CVPixelBufferRef from,CVPixelBufferRef to,const float p[4],bool ours)
{
    static uint64_t seen[24];
    static unsigned count;
    const uint32_t a=CVPixelBufferGetPixelFormatType(from),b=CVPixelBufferGetPixelFormatType(to);
    uint64_t shape=((uint64_t)a<<32|b)*31+CVPixelBufferGetWidth(from)*7919+CVPixelBufferGetWidth(to)*104729+(uint64_t)p[0]*13+(uint64_t)p[2]*17+ours;
    unsigned n=__atomic_load_n(&count,__ATOMIC_ACQUIRE);
    for (unsigned i=0;i<n && i<24;i++) if (seen[i]==shape) return;
    if (n>=24) return;
    seen[n]=shape;
    __atomic_store_n(&count,n+1,__ATOMIC_RELEASE);
    hakios_camera_say("transfer: %zux%zu %c%c%c%c, %.0f %.0f %.0f %.0f of it, to %zux%zu %c%c%c%c %s",CVPixelBufferGetWidth(from),CVPixelBufferGetHeight(from),
        a>>24,a>>16&255,a>>8&255,a&255,p[0],p[1],p[2],p[3],CVPixelBufferGetWidth(to),CVPixelBufferGetHeight(to),b>>24,b>>16&255,b>>8&255,b&255,
        ours ? "by our shader" : "BY VIDEOTOOLBOX");
}
static OSStatus transfer(VTPixelTransferSessionRef session,CVPixelBufferRef from,CVPixelBufferRef to)
{
    float part[4]={0};
    bool ours=session && from && to && plain(session) && source_part(session,from,part) && coral_gpu_scale(from,to,part);
    if (from && to) told(from,to,part,ours);
    if (!ours) return VTPixelTransferSessionTransferImage(session,from,to);
    // Said to be changed, as every surface the GPU has drawn into (camera_device.c, moving_done())
    if (CVPixelBufferLockBaseAddress(to,0)==kCVReturnSuccess) CVPixelBufferUnlockBaseAddress(to,0);
    CVBufferPropagateAttachments(from,to);
    return noErr;
}
__attribute__((used,section("__DATA,__interpose"))) static const struct { const void *ours,*theirs; } transfer_interposed[]={
    {(const void *)transfer,(const void *)VTPixelTransferSessionTransferImage},
};
