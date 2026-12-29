// SPDX-License-Identifier: MIT
// The loop as every search field has it: every message asks again at once. As in
// AssistantServices, a message from any queue but the object's own is a crash.
#import <Foundation/Foundation.h>
#include <assert.h>
static unsigned heard;
@interface AFDictationConnection : NSObject {
    NSObject<OS_dispatch_queue> *_internalQueue;
}
- (void)_tellSpeechDelegateAvailabilityChanged;
- (void)ask:(unsigned)times;
@end
@implementation AFDictationConnection
- (instancetype)init
{
    if ((self=[super init])) _internalQueue=dispatch_queue_create("dictation",DISPATCH_QUEUE_SERIAL);
    return self;
}
- (void)_tellSpeechDelegateAvailabilityChanged { dispatch_assert_queue(_internalQueue); heard++; }
- (void)ask:(unsigned)times
{
    dispatch_sync(_internalQueue,^{ for (unsigned i=0;i<times;i++) [self _tellSpeechDelegateAvailabilityChanged]; });
}
@end
#include "../user/dictation.m"
int main(void)
{
    AFDictationConnection *c=[AFDictationConnection new];
    [c ask:100000];
    assert(heard==DICTATION_FREE && atomic_load(&dictation_waiting));
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:DICTATION_SECONDS+0.5]];
    [c ask:0];                                                               // After what the queue still had
    assert(heard==DICTATION_FREE+1 && !atomic_load(&dictation_waiting));      // The last one arrives
    puts("dictation PASS");
}
