// SPDX-License-Identifier: MIT
// The loop as every search field has it: every message asks again at once.
#import <Foundation/Foundation.h>
#include <assert.h>
static unsigned heard;
@interface AFDictationConnection : NSObject
- (void)_tellSpeechDelegateAvailabilityChanged;
@end
@implementation AFDictationConnection
- (void)_tellSpeechDelegateAvailabilityChanged { heard++; }
@end
#include "../user/dictation.m"
int main(void)
{
    AFDictationConnection *c=[AFDictationConnection new];
    for (unsigned i=0;i<100000;i++) [c _tellSpeechDelegateAvailabilityChanged];
    assert(heard==DICTATION_FREE && atomic_load(&dictation_waiting));
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:DICTATION_SECONDS+0.5]];
    assert(heard==DICTATION_FREE+1 && !atomic_load(&dictation_waiting));      // The last one arrives
    puts("dictation PASS");
}
