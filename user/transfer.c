// SPDX-License-Identifier: MIT
// VideoToolbox's scaling and turning of pictures in cameracaptured. An iPhone has hardware for it.
// Without, VideoToolbox has a shader for every case there is, and the one behind the camera's
// preview took the Adreno 640 50 ms for each picture. The plain cases are done here
// (camera_gpu.m); all else goes on to VideoToolbox.
#include <CoreGraphics/CoreGraphics.h>
#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>
#include <stdlib.h>
#include "camera_gpu.h"
#include "entry.h"

extern void hakios_camera_say(const char *format,...) __attribute__((format(printf,1,2)));

static bool number(CFDictionaryRef d,CFStringRef key,float *to)
{
    CFTypeRef v=CFDictionaryGetValue(d,key);
    return v && CFGetTypeID(v)==CFNumberGetTypeID() && CFNumberGetValue(v,kCFNumberFloatType,to);
}
static void whole(CVPixelBufferRef of,float part[4])
{
    part[0]=part[1]=0;
    part[2]=CVPixelBufferGetWidth(of);
    part[3]=CVPixelBufferGetHeight(of);
}
static bool inside(const float r[4],const float all[4])
{
    return r[0]>=0 && r[1]>=0 && r[2]>=1 && r[3]>=1 && r[0]+r[2]<=all[2]+0.5f && r[1]+r[3]<=all[3]+0.5f;
}
// The part of the source that is taken: all of it unless the session says otherwise. False: something not known here.
static bool source_part(VTPixelTransferSessionRef session,CVPixelBufferRef from,float part[4])
{
    CFTypeRef v=NULL;
    whole(from,part);
    (void)VTSessionCopyProperty(session,CFSTR("SourceCropRectangle"),NULL,&v);
    if (!v) return true;
    bool known=CFGetTypeID(v)==CFDictionaryGetTypeID();
    float r[4];
    if (known) known=number(v,CFSTR("X"),&r[0]) && number(v,CFSTR("Y"),&r[1]) && number(v,CFSTR("Width"),&r[2]) && number(v,CFSTR("Height"),&r[3]);
    CFRelease(v);
    if (!known) return false;
    // An empty one is none.
    if (r[2]<1 || r[3]<1) return true;
    if (!inside(r,part)) return false;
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
// How it is to be turned and mirrored. False: a way not known here
static bool turn_of(VTPixelRotationSessionRef session,unsigned *quarters,bool *across,bool *down)
{
    CFTypeRef v=NULL;
    *quarters=0;
    *across=*down=false;
    (void)VTSessionCopyProperty(session,kVTPixelRotationPropertyKey_Rotation,NULL,&v);
    if (v) {
        const CFStringRef ways[4]={kVTRotation_0,kVTRotation_CW90,kVTRotation_180,kVTRotation_CCW90};
        while (*quarters<4 && !CFEqual(v,ways[*quarters])) (*quarters)++;
        CFRelease(v);
        if (*quarters==4) return false;
    }
    v=NULL;
    (void)VTSessionCopyProperty(session,kVTPixelRotationPropertyKey_FlipHorizontalOrientation,NULL,&v);
    if (v) { *across=CFEqual(v,kCFBooleanTrue); CFRelease(v); }
    v=NULL;
    (void)VTSessionCopyProperty(session,kVTPixelRotationPropertyKey_FlipVerticalOrientation,NULL,&v);
    if (v) { *down=CFEqual(v,kCFBooleanTrue); CFRelease(v); }
    return true;
}
static void told(const char *what,CVPixelBufferRef from,CVPixelBufferRef to,const float p[4],unsigned turn,bool ours)
{
    static uint64_t seen[24];
    static unsigned count;
    const uint32_t a=CVPixelBufferGetPixelFormatType(from),b=CVPixelBufferGetPixelFormatType(to);
    uint64_t shape=((uint64_t)a<<32|b)*31+CVPixelBufferGetWidth(from)*7919+CVPixelBufferGetWidth(to)*104729+(uint64_t)p[2]*17+turn*4+ours+(uint64_t)what[0]*65537;
    unsigned n=__atomic_load_n(&count,__ATOMIC_ACQUIRE);
    for (unsigned i=0;i<n && i<24;i++) if (seen[i]==shape) return;
    if (n>=24) return;
    seen[n]=shape;
    __atomic_store_n(&count,n+1,__ATOMIC_RELEASE);
    hakios_camera_say("%s: %zux%zu %c%c%c%c, %.0f %.0f %.0f %.0f of it, way %u, to %zux%zu %c%c%c%c %s",what,CVPixelBufferGetWidth(from),CVPixelBufferGetHeight(from),
        a>>24,a>>16&255,a>>8&255,a&255,p[0],p[1],p[2],p[3],turn,CVPixelBufferGetWidth(to),CVPixelBufferGetHeight(to),b>>24,b>>16&255,b>>8&255,b&255,
        ours ? "by our shader" : "BY VIDEOTOOLBOX");
}
static OSStatus drawn(CVPixelBufferRef from,CVPixelBufferRef to)
{
    // Said to be changed, as every surface the GPU has drawn into (camera_device.c, moving_done())
    if (CVPixelBufferLockBaseAddress(to,0)==kCVReturnSuccess) CVPixelBufferUnlockBaseAddress(to,0);
    CVBufferPropagateAttachments(from,to);
    return noErr;
}

ENTRY_PAGE;
ENTRY_ORIGINAL(transfer_theirs);
ENTRY_ORIGINAL(rotate_theirs);
ENTRY_ORIGINAL(rotate_part_theirs);
ENTRY_PAGE_END;
extern OSStatus transfer_theirs(VTPixelTransferSessionRef session,CVPixelBufferRef from,CVPixelBufferRef to);
extern OSStatus rotate_theirs(VTPixelRotationSessionRef session,CVPixelBufferRef from,CVPixelBufferRef to);
extern OSStatus rotate_part_theirs(VTPixelRotationSessionRef session,CVPixelBufferRef from,CVPixelBufferRef to,CGRect part,CGRect into);

static OSStatus transfer(VTPixelTransferSessionRef session,CVPixelBufferRef from,CVPixelBufferRef to)
{
    float part[4]={0};
    bool ours=session && from && to && plain(session) && source_part(session,from,part) && coral_gpu_scale(from,to,part,0,false,false);
    if (from && to) told("transfer",from,to,part,0,ours);
    return ours ? drawn(from,to) : transfer_theirs(session,from,to);
}
static bool turned(VTPixelRotationSessionRef session,CVPixelBufferRef from,CVPixelBufferRef to,const float part[4])
{
    unsigned quarters=0;
    bool across=false,down=false;
    bool ours=turn_of(session,&quarters,&across,&down) && coral_gpu_scale(from,to,part,quarters,across,down);
    told("rotation",from,to,part,quarters+(across ? 10 : 0)+(down ? 100 : 0),ours);
    return ours;
}
static OSStatus rotate(VTPixelRotationSessionRef session,CVPixelBufferRef from,CVPixelBufferRef to)
{
    float part[4];
    if (!session || !from || !to) return rotate_theirs(session,from,to);
    whole(from,part);
    return turned(session,from,to,part) ? drawn(from,to) : rotate_theirs(session,from,to);
}
static OSStatus rotate_part(VTPixelRotationSessionRef session,CVPixelBufferRef from,CVPixelBufferRef to,CGRect p,CGRect into)
{
    if (!session || !from || !to) return rotate_part_theirs(session,from,to,p,into);
    const float part[4]={(float)p.origin.x,(float)p.origin.y,(float)p.size.width,(float)p.size.height};
    float all[4],full[4];
    whole(from,all);
    whole(to,full);
    // All of the new picture is filled, or it is not a plain case.
    const bool fills=into.origin.x==0 && into.origin.y==0 && into.size.width==full[2] && into.size.height==full[3];
    if (inside(part,all) && fills && turned(session,from,to,part)) return drawn(from,to);
    if (!fills) told("rotation into a part",from,to,part,0,false);
    return rotate_part_theirs(session,from,to,p,into);
}

extern const void *_dyld_get_shared_cache_range(size_t *length);
static const struct entry entries[]={        // iOS 27.2.1, 24B156
    {0x18edc31ac,{0xd503237f,0xd10543ff,0xa90f6ffc,0xa91067fa},(const void *)transfer,(const void *)transfer_theirs},
    {0x18f02f924,{0xd503237f,0xd103c3ff,0x6d053bef,0x6d0633ed},(const void *)rotate,(const void *)rotate_theirs},
    {0x18f2c0ac4,{0xd503237f,0xd10643ff,0x6d0f3bef,0x6d1033ed},(const void *)rotate_part,(const void *)rotate_part_theirs},
};
// Apple's chips keep pictures packed in memory in a way of their own, and CMCapture has a table of
// which chips do. This GPU does not: FigCapturePlatformSupportsUniversalCompression and the one for
// packing with loss say no. With a yes, no buffer for a film could be made (-6680).
static const struct coral_words packing[]={
    {0x1b0adeea4,2,{0xd01ee108,0xf940b508},{0x52800000,0xd65f03c0}},
    {0x1b0ab6974,2,{0xd01ee248,0xf940b508},{0x52800000,0xd65f03c0}},
};
// Some two minutes after every start CMCapture has the shaders of Apple's own photograph processing
// made (PrewarmThreadSafeSBPs). Most of them this GPU's driver refuses, none is ever used, since the
// photographs are ours, and it takes more than one processor for many seconds, just when somebody
// begins to use the phone. It returns at once now.
static const struct coral_words prepares={0x1b0db9048,2,{0xd503237f,0xa9ba6ffc},{0xd65f03c0,0xa9ba6ffc}};
__attribute__((constructor)) static void coral_transfer_start(void)
{
    size_t length=0;
    const uintptr_t cache=(uintptr_t)_dyld_get_shared_cache_range(&length);
    int put[3]={-1,-1,-1};
    if (strcmp(getprogname(),"cameracaptured") || !cache) return;
    for (unsigned i=0;i<3;i++) put[i]=entry_put(&entries[i],cache-CORAL_CACHE_BASE);
    int packs[2];
    for (unsigned i=0;i<2;i++) packs[i]=coral_words_put(&packing[i],cache-CORAL_CACHE_BASE);
    const int left=coral_words_put(&prepares,cache-CORAL_CACHE_BASE);
    hakios_camera_say("transfer: VideoToolbox's scaling and turning are ours: %d %d %d, no packed pictures: %d %d, Apple's processing is not prepared: %d",
        put[0],put[1],put[2],packs[0],packs[1],left);
}
