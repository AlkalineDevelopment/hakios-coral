// SPDX-License-Identifier: MIT
// A local stand-in. No iOS framework, device, or running application is used.
#import <Foundation/Foundation.h>
#include <assert.h>
#include "coral_display.h"

#ifdef MISMATCH
typedef double Mode;
#elif defined(NARROW)
typedef int Mode;
#else
typedef long long Mode;
#endif

static unsigned observed[CORAL_BL_COUNT];
static int requests, callbacks, curves;
static Mode delivered[6];
static CFAbsoluteTime times[6];

void coral_display_notify(unsigned event)
{
    assert(event<CORAL_BL_COUNT);
    ++observed[event];
}

@interface BLSHOSDisplayInterface : NSObject
- (void)transitionToDisplayMode:(Mode)mode withDuration:(double)d
    didChangeAlwaysOnBrightnessCurve:(void (^)(void))curve;
- (void)didCompleteTransitionToDisplayMode:(Mode)mode withError:(id)error;
@end

@implementation BLSHOSDisplayInterface
- (void)transitionToDisplayMode:(Mode)mode withDuration:(double)d
    didChangeAlwaysOnBrightnessCurve:(void (^)(void))curve
{
    (void)mode;
    (void)d;
    ++requests;
    if (curve) curve();
}
- (void)didCompleteTransitionToDisplayMode:(Mode)mode withError:(id)error
{
    assert([NSThread isMainThread] && !error && callbacks<6);
    times[callbacks]=CFAbsoluteTimeGetCurrent();
    delivered[callbacks++]=mode;
    if (mode==3)
        [self transitionToDisplayMode:4 withDuration:0 didChangeAlwaysOnBrightnessCurve:nil];
}
@end

@interface SBBacklightIdleTimer : NSObject
- (double)_effectiveTimeoutForBaseTimeout:(double)base;
@end
@implementation SBBacklightIdleTimer
- (double)_effectiveTimeoutForBaseTimeout:(double)base { return base; }
@end

int main(void)
{
    @autoreleasepool {
        SBBacklightIdleTimer *timer=[SBBacklightIdleTimer new];
        assert([timer _effectiveTimeoutForBaseTimeout:0]==0);
        assert([timer _effectiveTimeoutForBaseTimeout:-1]==-1);
#ifdef CORAL_WD_TRIAL
        assert([timer _effectiveTimeoutForBaseTimeout:20]==320);
#else
        assert([timer _effectiveTimeoutForBaseTimeout:20]==20);
#endif
        BLSHOSDisplayInterface *panel=[BLSHOSDisplayInterface new];
        void (^curve)(void)=^{ ++curves; };
#ifdef MISMATCH
        assert(observed[CORAL_BL_REJECTED]==1 && !observed[CORAL_BL_INSTALLED]);
        [panel transitionToDisplayMode:2 withDuration:0 didChangeAlwaysOnBrightnessCurve:curve];
        assert(requests==1 && curves==1 && !observed[CORAL_BL_REQUEST] && !callbacks);
#else
        assert(observed[CORAL_BL_INSTALLED]==1 && !observed[CORAL_BL_REJECTED]);
        CFAbsoluteTime start=CFAbsoluteTimeGetCurrent();
        [panel transitionToDisplayMode:1 withDuration:.035 didChangeAlwaysOnBrightnessCurve:curve];
        assert(requests==1 && curves==1 && !callbacks);
        [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.1]];
        assert(callbacks==1 && delivered[0]==1 && times[0]-start>=.030);
        // A long first ramp gives way to a short one, whose completion
        // starts another transition. Wait past both original deadlines.
        [panel transitionToDisplayMode:2 withDuration:.12 didChangeAlwaysOnBrightnessCurve:curve];
        [panel transitionToDisplayMode:3 withDuration:.012 didChangeAlwaysOnBrightnessCurve:curve];
        [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.20]];
        assert(callbacks==4 && delivered[1]==2 && delivered[2]==3 && delivered[3]==4);
        [panel transitionToDisplayMode:5 withDuration:NAN didChangeAlwaysOnBrightnessCurve:nil];
        [panel transitionToDisplayMode:6 withDuration:-1 didChangeAlwaysOnBrightnessCurve:nil];
        [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.10]];
        assert(requests==6 && curves==3 && callbacks==6 && delivered[4]==5 && delivered[5]==6);
        assert(observed[CORAL_BL_REQUEST]==6 && observed[CORAL_BL_DONE]==6);
#endif
    }
}
