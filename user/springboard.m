// SPDX-License-Identifier: APSL-2.0
// Linked into SpringBoard's display component for the lock screen profiles.
// Adapted from Cepheus inject_sb.c, 2026-12-28, see NOTICE.md. Only the two
// answers that this phone has no service for, and the plain clock.
#import <Foundation/Foundation.h>
#include <ptrauth.h>
#include "hook.h"

// 24B156 shared cache, before the slide. The replacements depend on what
// the originals do, so another build must stay as it is.
#define CACHE_BASE 0x180000000UL
#ifdef CORAL_DISPLAY_TEST
extern uintptr_t coral_test_activation,coral_test_setup;
#define ACTIVATION_IMP coral_test_activation
#define SETUP_IMP coral_test_setup
#else
#define ACTIVATION_IMP 0x2274356b8UL
#define SETUP_IMP 0x22757d3fcUL
#endif

extern const void *_dyld_get_shared_cache_range(size_t *);

// The original asks MobileActivation and keeps the answer in the int at +8:
// 2 is activated. Without an answer SpringBoard opens Setup, never the
// lock screen.
enum { STATE_OFFSET=8, STATE_ACTIVATED=2 };
static void activation_state(id self,SEL selector)
{
    (void)selector;
    *(int *)((char *)(__bridge void *)self+STATE_OFFSET)=STATE_ACTIVATED;
    coral_display_notify(CORAL_UI_ACTIVATED);
}

// Zero is no reason to run Setup. The original still does its own work.
static BOOL (*original_reason)(id,SEL,unsigned long);
static BOOL setup_reason(id self,SEL selector,unsigned long reason)
{
    if (reason) coral_display_notify(CORAL_UI_SETUP);
    return original_reason(self,selector,0);
}

static bool matches(Method m,const char *types,uintptr_t address,uintptr_t slide)
{
    const char *found=m ? method_getTypeEncoding(m) : NULL;
    return found && !strcmp(found,types) &&
        (uintptr_t)ptrauth_strip((void *)method_getImplementation(m),ptrauth_key_function_pointer)==address+slide;
}

// CoreAnimation's software renderer draws neither the clock's glass nor its
// vibrancy. Use Apple's own switches for solid digits. The argument domain
// lasts as long as this process, so nothing stays on Data for a Metal boot.
static void plain_clock(void)
{
    if (coral_metal_on()) return;      // backboardd draws both on the GPU
    NSUserDefaults *prefs=[NSUserDefaults standardUserDefaults];
    NSMutableDictionary *domain=[NSMutableDictionary dictionaryWithDictionary:
        [prefs volatileDomainForName:NSArgumentDomain]];
    [domain setObject:@YES forKey:@"SBDisallowGlassTime"];
    [domain setObject:@YES forKey:@"BSUIVibrancyEffectViewDisabled"];
    [prefs removeVolatileDomainForName:NSArgumentDomain];
    [prefs setVolatileDomain:domain forName:NSArgumentDomain];
}

// The Clock icon's second hand sweeps at 12 frames a second for as long as the
// home screen is up, 5 ms of the GPU for each (run 130). The original answers
// NO in Low Power Mode, and the hand then ticks once a second by iOS's own
// timer. Always that here.
static BOOL hand_ticks(id self,SEL selector) { (void)self; (void)selector; return NO; }
static void quiet_clock_icon(void)
{
    Method m=coral_method("SBHClockApplicationIconImageView",false,"sweepsSecondHand");
    const char *type=m ? method_getTypeEncoding(m) : NULL;
    if (type && !strcmp(type,"B16@0:8")) method_setImplementation(m,(IMP)hand_ticks);
}

__attribute__((constructor)) static void coral_lock_start(void)
{
    if (strcmp(getprogname(),"SpringBoard")) return;
    @autoreleasepool { plain_clock(); }
    quiet_clock_icon();
    size_t length=0;
    uintptr_t cache=(uintptr_t)_dyld_get_shared_cache_range(&length),slide=cache-CACHE_BASE;
    Method state=coral_method("SBLockdownManager",false,"_setupActivationState");
    Method reason=coral_method("SBSetupManager",false,"_setSetupRequiredReason:");
    // Both or neither. One known method is no proof of a known build.
    if (!cache || !matches(state,"v16@0:8",ACTIVATION_IMP,slide) ||
        !matches(reason,"B24@0:8Q16",SETUP_IMP,slide) ||
        class_getInstanceSize(objc_getClass("SBLockdownManager"))<STATE_OFFSET+sizeof(int)) {
        coral_display_notify(CORAL_UI_REJECTED);
        return;
    }
    original_reason=(BOOL (*)(id,SEL,unsigned long))method_getImplementation(reason);
    method_setImplementation(reason,(IMP)setup_reason);
    method_setImplementation(state,(IMP)activation_state);
    coral_display_notify(CORAL_UI_INSTALLED);
}
