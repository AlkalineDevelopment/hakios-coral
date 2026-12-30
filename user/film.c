// SPDX-License-Identifier: MIT
// What reaches the node that joins picture, sound and notes to a film, said once for each input and
// again when a film is asked for. Only in a build with the camera's messages.
#if CORAL_CAMERA_LOG
#include <CoreMedia/CoreMedia.h>
#include <mach-o/dyld.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <string.h>

extern void hakios_camera_say(const char *format,...) __attribute__((format(printf,1,2)));
typedef void (*render_fn)(id,SEL,CMSampleBufferRef,id);
typedef void (*state_fn)(id,SEL,int);
static render_fn join_theirs,compress_theirs;
static state_fn state_theirs;
static struct { unsigned long seen; unsigned told; } inputs[3][8];

static void what(const char *node,unsigned which,CMSampleBufferRef b,id input)
{
    const unsigned long n=((unsigned long (*)(id,SEL))objc_msgSend)(input,sel_registerName("index"));
    if (n>=8) return;
    const unsigned long seen=__atomic_add_fetch(&inputs[which][n].seen,1,__ATOMIC_RELAXED);
    if (inputs[which][n].told && seen%600) return;
    inputs[which][n].told=1;
    CMFormatDescriptionRef f=b ? CMSampleBufferGetFormatDescription(b) : NULL;
    const uint32_t type=f ? CMFormatDescriptionGetMediaType(f) : '----',kind=f ? CMFormatDescriptionGetMediaSubType(f) : '----';
    const CMTime at=b ? CMSampleBufferGetPresentationTimeStamp(b) : kCMTimeInvalid;
    hakios_camera_say("film: %s, input %lu, number %lu: %c%c%c%c %c%c%c%c, %ld samples at %.3f, picture %d, data %d",node,n,seen,
        type>>24,type>>16&255,type>>8&255,type&255,kind>>24,kind>>16&255,kind>>8&255,kind&255,b ? (long)CMSampleBufferGetNumSamples(b) : -1L,
        CMTIME_IS_VALID(at) ? CMTimeGetSeconds(at) : -1.0,b && CMSampleBufferGetImageBuffer(b),b && CMSampleBufferGetDataBuffer(b));
}
static void join(id self,SEL sel,CMSampleBufferRef b,id input)
{
    what("joined",0,b,input);
    join_theirs(self,sel,b,input);
}
static void compress(id self,SEL sel,CMSampleBufferRef b,id input)
{
    what("encoder",1,b,input);
    compress_theirs(self,sel,b,input);
}
static void state(id self,SEL sel,int to)
{
    hakios_camera_say("film: state %d; until now %lu %lu %lu %lu %lu %lu on its inputs, %lu to the encoder",to,inputs[0][0].seen,inputs[0][1].seen,inputs[0][2].seen,
        inputs[0][3].seen,inputs[0][4].seen,inputs[0][5].seen,inputs[1][0].seen);
    for (unsigned i=0;i<8;i++) inputs[0][i].told=inputs[1][i].told=0;
    state_theirs(self,sel,to);
}
// The node that keeps the last seconds for a Live Photo. It lets go of every picture while one of
// these is not as it wants it.
static render_fn stage_theirs;
static int flag(id self,const char *name)
{
    Ivar v=class_getInstanceVariable(object_getClass(self),name);
    return v ? *((const uint8_t *)self+ivar_getOffset(v)) : -1;
}
static void stage(id self,SEL sel,CMSampleBufferRef b,id input)
{
    static unsigned long seen[4];
    const unsigned long n=((unsigned long (*)(id,SEL))objc_msgSend)(input,sel_registerName("index")),times=n<4 ? __atomic_add_fetch(&seen[n],1,__ATOMIC_RELAXED) : 0;
    what("staged",2,b,input);
    stage_theirs(self,sel,b,input);
    if (n>=4 || (times!=1 && times%100)) return;
    Ivar v=class_getInstanceVariable(object_getClass(self),"_stagingQueues");
    id queues=v ? object_getIvar(self,v) : NULL;
    unsigned long count=queues ? ((unsigned long (*)(id,SEL))objc_msgSend)(queues,sel_registerName("count")) : 0,held[3]={0};
    for (unsigned long i=0;i<count && i<3;i++) held[i]=((unsigned long (*)(id,SEL))objc_msgSend)(((id (*)(id,SEL,unsigned long))objc_msgSend)(queues,sel_registerName("objectAtIndexedSubscript:"),i),sel_registerName("count"));
    hakios_camera_say("film: staged %lu on input %lu; suspended %d, first sound %d, first picture %d, ready %d, open %d; kept %lu %lu %lu",times,n,flag(self,"_stagingSuspended"),
        flag(self,"_haveSeenFirstAudioSampleBuffer"),flag(self,"_haveSeenFirstVideoSampleBuffer"),flag(self,"_readyToReceiveRequests"),flag(self,"_valveOpen"),held[0],held[1],held[2]);
}
static IMP put(const char *name,const char *method,const char *types,IMP ours)
{
    Class c=objc_getClass(name);
    Method m=c ? class_getInstanceMethod(c,sel_registerName(method)) : NULL;
    if (!m || strcmp(method_getTypeEncoding(m),types)) {
        hakios_camera_say("film: %s %s is %s",name,method,m ? method_getTypeEncoding(m) : "not there");
        return NULL;
    }
    // The class's own, not one it only inherits
    IMP was=method_getImplementation(m);
    if (!class_addMethod(c,sel_registerName(method),ours,types)) method_setImplementation(m,ours);
    return was;
}
// CMCapture may come after this library, as for inject_capture.c.
static void film_image(__unused const struct mach_header *header,__unused intptr_t slide)
{
    static bool done;
    if (done || !objc_getClass("BWFileCoordinatorNode") || !objc_getClass("BWVideoCompressorNode")) return;
    done=true;
    // Each only when the original is known: it is called from the first moment on.
    static const char render[]="v32@0:8^{opaqueCMSampleBuffer=}16@24";
    Class c=objc_getClass("BWFileCoordinatorNode"),e=objc_getClass("BWVideoCompressorNode");
    Method m=c ? class_getInstanceMethod(c,sel_registerName("renderSampleBuffer:forInput:")) : NULL;
    if (m) join_theirs=(render_fn)method_getImplementation(m);
    m=e ? class_getInstanceMethod(e,sel_registerName("renderSampleBuffer:forInput:")) : NULL;
    if (m) compress_theirs=(render_fn)method_getImplementation(m);
    m=c ? class_getInstanceMethod(c,sel_registerName("_setRecordingState:")) : NULL;
    if (m) state_theirs=(state_fn)method_getImplementation(m);
    if (join_theirs) (void)put("BWFileCoordinatorNode","renderSampleBuffer:forInput:",render,(IMP)join);
    if (compress_theirs) (void)put("BWVideoCompressorNode","renderSampleBuffer:forInput:",render,(IMP)compress);
    if (state_theirs) (void)put("BWFileCoordinatorNode","_setRecordingState:","v20@0:8i16",(IMP)state);
    c=objc_getClass("BWIrisStagingNode");
    m=c ? class_getInstanceMethod(c,sel_registerName("renderSampleBuffer:forInput:")) : NULL;
    if (m) stage_theirs=(render_fn)method_getImplementation(m);
    if (stage_theirs) (void)put("BWIrisStagingNode","renderSampleBuffer:forInput:",render,(IMP)stage);
    hakios_camera_say("film: what reaches it is said, %d %d %d",join_theirs!=NULL,compress_theirs!=NULL,state_theirs!=NULL);
}
__attribute__((constructor)) static void coral_film_start(void)
{
    if (!strcmp(getprogname(),"cameracaptured")) _dyld_register_func_for_add_image(film_image);
}
#endif
