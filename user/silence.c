// SPDX-License-Identifier: MIT
// Silence for a camera session on a phone whose microphones are not there yet. A film begins only
// when there is a picture and a sound, so with a source that gives nothing it never began. This
// sends silent sound to the audio source's output, on time, from its start to its stop.
#include <CoreMedia/CoreMedia.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include "silence.h"

extern void hakios_camera_say(const char *format,...) __attribute__((format(printf,1,2)));
enum { RATE=48000, PACKET=1024, LATE=12 };

static struct {
    id node;
    dispatch_queue_t queue;
    dispatch_source_t timer;
    CMAudioFormatDescriptionRef format;
    CMTime from;                        // On the host's clock, as the pictures' times are
    int64_t frames,packets;
} silence;
static pthread_mutex_t silence_lock=PTHREAD_MUTEX_INITIALIZER;

static CMSampleBufferRef silent_packet(CMTime at)
{
    const size_t bytes=PACKET*4;
    CMBlockBufferRef block=NULL;
    CMSampleBufferRef packet=NULL;
    if (CMBlockBufferCreateWithMemoryBlock(NULL,NULL,bytes,NULL,NULL,0,bytes,kCMBlockBufferAssureMemoryNowFlag,&block)) return NULL;
    if (!CMBlockBufferFillDataBytes(0,block,0,bytes))
        (void)CMAudioSampleBufferCreateReadyWithPacketDescriptions(NULL,block,silence.format,PACKET,at,NULL,&packet);
    CFRelease(block);
    return packet;
}
static void silent_tick(__unused void *context)
{
    const CMTime now=CMClockGetTime(CMClockGetHostTimeClock());
    id output=((id (*)(id,SEL))objc_msgSend)(silence.node,sel_registerName("output"));
    if (!output) return;
    // Held up for long: what is missing is left out. The times say so.
    int64_t due=(int64_t)(CMTimeGetSeconds(CMTimeSubtract(now,silence.from))*RATE);
    if (due-silence.frames>LATE*PACKET) silence.frames=due-PACKET;
    while (silence.frames+PACKET<=due) {
        CMSampleBufferRef packet=silent_packet(CMTimeAdd(silence.from,CMTimeMake(silence.frames,RATE)));
        silence.frames+=PACKET;
        if (!packet) return;
        ((void (*)(id,SEL,CMSampleBufferRef))objc_msgSend)(output,sel_registerName("emitSampleBuffer:"),packet);
        CFRelease(packet);
        if (!silence.packets++) hakios_camera_say("silence: the first packet of it is given");
    }
}
static void nothing(__unused void *context) {}
void coral_silence_stop(id node)
{
    pthread_mutex_lock(&silence_lock);
    if (silence.timer && (!node || node==silence.node)) {
        dispatch_source_cancel(silence.timer);
        // Not one more after this returns
        dispatch_sync_f(silence.queue,NULL,nothing);
        dispatch_release(silence.timer);
        silence.timer=NULL;
        CFRelease((CFTypeRef)silence.node);
        hakios_camera_say("silence: over after %lld packets",(long long)silence.packets);
        silence.node=NULL;
    }
    pthread_mutex_unlock(&silence_lock);
}
void coral_silence_start(id node)
{
    coral_silence_stop(NULL);
    pthread_mutex_lock(&silence_lock);
    if (!silence.format) {
        const AudioStreamBasicDescription d={.mSampleRate=RATE,.mFormatID=kAudioFormatLinearPCM,.mFormatFlags=kAudioFormatFlagIsSignedInteger|kAudioFormatFlagIsPacked,
            .mBytesPerPacket=4,.mFramesPerPacket=1,.mBytesPerFrame=4,.mChannelsPerFrame=2,.mBitsPerChannel=16};
        (void)CMAudioFormatDescriptionCreate(NULL,&d,0,NULL,0,NULL,NULL,&silence.format);
    }
    if (!silence.queue)
        silence.queue=dispatch_queue_create("coral.camera.silence",dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL,QOS_CLASS_USER_INITIATED,0));
    if (silence.format && silence.queue && node) {
        silence.node=(id)CFRetain((CFTypeRef)node);
        silence.from=CMClockGetTime(CMClockGetHostTimeClock());
        silence.frames=silence.packets=0;
        silence.timer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,silence.queue);
        dispatch_source_set_event_handler_f(silence.timer,silent_tick);
        dispatch_source_set_timer(silence.timer,DISPATCH_TIME_NOW,20*NSEC_PER_MSEC,2*NSEC_PER_MSEC);
        dispatch_activate(silence.timer);
    }
    pthread_mutex_unlock(&silence_lock);
}
bool coral_silence_next(id node,CMTime *at)
{
    pthread_mutex_lock(&silence_lock);
    const bool on=silence.timer && node==silence.node;
    if (on) *at=CMTimeAdd(silence.from,CMTimeMake(__atomic_load_n(&silence.frames,__ATOMIC_RELAXED),RATE));
    pthread_mutex_unlock(&silence_lock);
    return on;
}
