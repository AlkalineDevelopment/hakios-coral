// SPDX-License-Identifier: MIT
// SpringBoard's two answers and the plain clock against local stand-ins.
// No iOS framework, device or running application is used.
#import <Foundation/Foundation.h>
#include <assert.h>
#include <objc/runtime.h>
#include <sys/sysctl.h>
#include "coral_display.h"

static unsigned observed[CORAL_DISPLAY_EVENTS];
void coral_display_notify(unsigned event)
{
    assert(event<CORAL_DISPLAY_EVENTS);
    ++observed[event];
}

#ifdef WRONG_TYPE
typedef long Reason;    // same width, other encoding
#else
typedef unsigned long Reason;
#endif

static int asked;
static unsigned long kept[3];
@interface SBLockdownManager : NSObject {
@public
    int state,guard;
}
- (void)_setupActivationState;
@end
@implementation SBLockdownManager
- (void)_setupActivationState { ++asked; state=0; }
@end

@interface SBSetupManager : NSObject
- (BOOL)_setSetupRequiredReason:(Reason)reason;
@end
@implementation SBSetupManager
- (BOOL)_setSetupRequiredReason:(Reason)reason
{
    kept[0]=(unsigned long)reason;
    ++kept[1];
    return reason==0;
}
@end

@interface SBHClockApplicationIconImageView : NSObject
- (BOOL)sweepsSecondHand;
@end
@implementation SBHClockApplicationIconImageView
- (BOOL)sweepsSecondHand { return YES; }
@end

// The hooks compare unslid cache addresses. Place this image's methods in
// an imaginary cache with a slide, as dyld would report it.
#define SLIDE 0x4c4000UL
uintptr_t coral_test_activation,coral_test_setup;
const void *_dyld_get_shared_cache_range(size_t *length);
const void *_dyld_get_shared_cache_range(size_t *length)
{
    *length=1UL<<32;
    return (const void *)(0x180000000UL+SLIDE);
}

static const char *arguments="-v cpus=8 coral_dsu=1 metal_procs=";
static int metal;
int coral_test_sysctl(const char *name,void *out,size_t *size,void *in,size_t n);
int coral_test_sysctl(const char *name,void *out,size_t *size,void *in,size_t n)
{
    // The kernel's answer, not a boot argument, says whether Metal is on.
    if (!strcmp(name,"kern.hakios.coral_metal")) {
        assert(!in && !n && *size==sizeof(int));
        if (metal<0) return -1;
        *(int *)out=metal;
        return 0;
    }
    assert(!strcmp(name,"kern.bootargs") && !in && !n && *size>=1024);
    if (!arguments) return -1;
    strcpy(out,arguments);
    *size=strlen(arguments)+1;
    return 0;
}
#define sysctlbyname coral_test_sysctl

// Set the expected addresses before the library's own constructor runs.
__attribute__((constructor(101))) static void addresses(void)
{
    IMP a=class_getMethodImplementation([SBLockdownManager class],@selector(_setupActivationState));
    IMP b=class_getMethodImplementation([SBSetupManager class],@selector(_setSetupRequiredReason:));
    coral_test_activation=(uintptr_t)a-SLIDE;
    coral_test_setup=(uintptr_t)b-SLIDE;
#ifdef WRONG_ADDRESS
    coral_test_setup+=4;
#endif
#ifdef WITH_METAL
    metal=1;
#endif
#ifdef UNREADABLE
    metal=-1;           // a kernel without the question has no Metal
#endif
}
#include "../user/springboard.m"

int main(void)
{
    @autoreleasepool {
#ifdef OTHER_PROGRAM
        assert([[SBHClockApplicationIconImageView new] sweepsSecondHand]);
#else
        assert(![[SBHClockApplicationIconImageView new] sweepsSecondHand]);     // Whatever becomes of the rest
#endif
        SBLockdownManager *lockdown=[SBLockdownManager new];
        SBSetupManager *setup=[SBSetupManager new];
        lockdown->guard=0x5aa5;
        [lockdown _setupActivationState];
        BOOL result=[setup _setSetupRequiredReason:7];
        assert(lockdown->guard==0x5aa5 && kept[1]==1);
#if defined(WRONG_ADDRESS) || defined(WRONG_TYPE) || defined(OTHER_PROGRAM)
        // Neither method may change, even though the first one matches.
        assert(asked==1 && !lockdown->state && kept[0]==7 && !result);
        assert(!observed[CORAL_UI_INSTALLED] && !observed[CORAL_UI_ACTIVATED] && !observed[CORAL_UI_SETUP]);
#ifdef OTHER_PROGRAM
        assert(!observed[CORAL_UI_REJECTED]);
#else
        assert(observed[CORAL_UI_REJECTED]==1);
#endif
#else
        assert(!asked && lockdown->state==2 && kept[0]==0 && result);
        [setup _setSetupRequiredReason:0];
        assert(kept[1]==2 && observed[CORAL_UI_SETUP]==1);
        assert(observed[CORAL_UI_INSTALLED]==1 && observed[CORAL_UI_ACTIVATED]==1 && !observed[CORAL_UI_REJECTED]);
#endif
        [lockdown release];
        [setup release];

        static NSString *const keys[]={@"SBDisallowGlassTime",@"BSUIVibrancyEffectViewDisabled"};
        for (unsigned i=0;i<2;i++) {
            // Apple's code may register its own default later.
            [[NSUserDefaults standardUserDefaults] registerDefaults:@{keys[i]:@NO}];
            bool plain=[[NSUserDefaults standardUserDefaults] boolForKey:keys[i]];
            Boolean valid=false;
            assert(plain==CFPreferencesGetAppBooleanValue((CFStringRef)keys[i],kCFPreferencesCurrentApplication,&valid));
#if defined(WITH_METAL) || defined(OTHER_PROGRAM)
            assert(!plain);
#else
            assert(plain && valid);
#endif
            // Nothing goes to the stored domain that a later Metal boot reads.
            CFPropertyListRef stored=CFPreferencesCopyValue((CFStringRef)keys[i],kCFPreferencesCurrentApplication,
                kCFPreferencesCurrentUser,kCFPreferencesAnyHost);
            assert(!stored);
        }
        // An argument given to the program is still there.
        assert([[NSUserDefaults standardUserDefaults] integerForKey:@"CoralExisting"]==42);
        puts("PASS activation answer, Setup reason, clock preferences");
    }
    return 0;
}
