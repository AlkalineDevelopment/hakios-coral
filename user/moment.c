// SPDX-License-Identifier: MIT
// A Live Photo's seconds before the shutter. cameracaptured keeps them as small JPEGs, made by
// the iPhone's JPEG block for every picture. There is none here, each picture was lost, and the
// Live Photo ended with "no film". Here they are kept as they are: a second and a half of them,
// some 40 of 4 MB. The node that would unpack the JPEGs lets such pictures pass.
// iOS stops this by itself while Live Photo is off in the app.
#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <mach-o/dyld.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <string.h>
#include "camera_gpu.h"

extern void hakios_camera_say(const char *format,...) __attribute__((format(printf,1,2)));
static pthread_mutex_t moment_lock=PTHREAD_MUTEX_INITIALIZER;
static CVPixelBufferPoolRef moment_pool;
static size_t moment_wide,moment_high;
static OSType moment_format;

// A buffer of the same size and format, from a pool that lets go of what is not used for a second
static CVPixelBufferRef moment_room(CVPixelBufferRef like)
{
    const size_t wide=CVPixelBufferGetWidth(like),high=CVPixelBufferGetHeight(like);
    const OSType format=CVPixelBufferGetPixelFormatType(like);
    CVPixelBufferRef room=NULL;
    pthread_mutex_lock(&moment_lock);
    if (!moment_pool || wide!=moment_wide || high!=moment_high || format!=moment_format) {
        if (moment_pool) CVPixelBufferPoolRelease(moment_pool);
        moment_pool=NULL;
        const int32_t numbers[3]={(int32_t)format,(int32_t)wide,(int32_t)high};
        const void *keys[4]={kCVPixelBufferPixelFormatTypeKey,kCVPixelBufferWidthKey,kCVPixelBufferHeightKey,kCVPixelBufferIOSurfacePropertiesKey},*values[4];
        for (unsigned i=0;i<3;i++) values[i]=CFNumberCreate(NULL,kCFNumberSInt32Type,&numbers[i]);
        values[3]=CFDictionaryCreate(NULL,NULL,NULL,0,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
        CFDictionaryRef wanted=CFDictionaryCreate(NULL,keys,values,4,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
        if (CVPixelBufferPoolCreate(NULL,NULL,wanted,&moment_pool)) moment_pool=NULL;
        CFRelease(wanted);
        for (unsigned i=0;i<4;i++) CFRelease(values[i]);
        moment_wide=wide;
        moment_high=high;
        moment_format=format;
    }
    if (moment_pool && CVPixelBufferPoolCreatePixelBuffer(NULL,moment_pool,&room)) room=NULL;
    pthread_mutex_unlock(&moment_lock);
    return room;
}
// All that is written on one of them, on the other too. Notes that somebody downstream may add to are copies
static void moment_notes(CMSampleBufferRef from,CMSampleBufferRef to)
{
    static const CMAttachmentMode modes[2]={kCMAttachmentMode_ShouldNotPropagate,kCMAttachmentMode_ShouldPropagate};
    for (unsigned m=0;m<2;m++) {
        CFDictionaryRef all=CMCopyDictionaryOfAttachments(NULL,from,modes[m]);
        if (!all) continue;
        const CFIndex n=CFDictionaryGetCount(all);
        if (n>0 && n<64) {
            const void *keys[64],*values[64];
            CFDictionaryGetKeysAndValues(all,keys,values);
            for (CFIndex i=0;i<n;i++) {
                CFTypeRef copy=CFGetTypeID(values[i])==CFDictionaryGetTypeID() ? (CFTypeRef)CFDictionaryCreateMutableCopy(NULL,0,values[i]) : CFRetain(values[i]);
                CMSetAttachment(to,keys[i],copy,modes[m]);
                CFRelease(copy);
            }
        }
        CFRelease(all);
    }
}
// In the place of -[BWIntermediateJPEGCompressor newJPEGSampleBufferFromUncompressedSampleBuffer:]
static CMSampleBufferRef moment_keep(__unused id self,__unused SEL sel,CMSampleBufferRef given)
{
    static unsigned long kept,lost;
    CVPixelBufferRef from=given ? CMSampleBufferGetImageBuffer(given) : NULL,room=from ? moment_room(from) : NULL;
    CMSampleBufferRef made=NULL;
    CMVideoFormatDescriptionRef format=NULL;
    CMSampleTimingInfo time;
    if (room) {
        const float whole[4]={0,0,(float)CVPixelBufferGetWidth(from),(float)CVPixelBufferGetHeight(from)};
        CVBufferPropagateAttachments(from,room);
        if (coral_gpu_scale(from,room,whole,0,false,false) && !CMSampleBufferGetSampleTimingInfo(given,0,&time) &&
            !CMVideoFormatDescriptionCreateForImageBuffer(NULL,room,&format) &&
            !CMSampleBufferCreateReadyWithImageBuffer(NULL,room,format,&time,&made)) moment_notes(given,made);
        if (format) CFRelease(format);
        CVPixelBufferRelease(room);
    }
    if (made ? !kept++ : !(lost++%100))
        hakios_camera_say("moment: %s, a picture of %zux%zu for a Live Photo, %lu kept, %lu lost",made ? "kept" : "LOST",from ? CVPixelBufferGetWidth(from) : 0,
            from ? CVPixelBufferGetHeight(from) : 0,kept,lost);
    return made;
}
static void moment_image(__unused const struct mach_header *header,__unused intptr_t slide)
{
    static bool done;
    Class c=done ? NULL : objc_getClass("BWIntermediateJPEGCompressor");
    if (!c) return;
    done=true;
    Method m=class_getInstanceMethod(c,sel_registerName("newJPEGSampleBufferFromUncompressedSampleBuffer:"));
    const char *types=m ? method_getTypeEncoding(m) : NULL;
    const bool ok=types && !strcmp(types,"^{opaqueCMSampleBuffer=}24@0:8^{opaqueCMSampleBuffer=}16");
    if (ok) (void)method_setImplementation(m,(IMP)moment_keep);
    hakios_camera_say("moment: Live Photos keep their pictures %s",ok ? "as they are" : types ? types : "AS JPEGS, NO SUCH METHOD");
}
__attribute__((constructor)) static void coral_moment_start(void)
{
    if (!strcmp(getprogname(),"cameracaptured")) _dyld_register_func_for_add_image(moment_image);
}
