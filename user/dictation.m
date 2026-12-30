// SPDX-License-Identifier: APSL-2.0
// Linked into the libraries of SpringBoard, Settings and every other app. This
// phone has neither speech files nor a network, so AssistantServices never keeps
// an answer about dictation. Each answer counts as a change, UIKit builds the
// keyboard's dock again and asks again. Spotlight took one core for as long as its
// search field was up (run 119), and App Library's search held up SpringBoard's
// main thread until touches and the lock button came minutes late (run 155).
// Pass three changes on, then one in five seconds, and always the last one. The
// original stops the program on any queue but the connection's own (run 156).
#include <dispatch/dispatch.h>
#include <mach-o/dyld.h>
#include <objc/runtime.h>
#include <stdatomic.h>
#include <time.h>
#include "motion_note.h"

enum { DICTATION_FREE=3, DICTATION_SECONDS=5 };
// AssistantServices
#define ASSISTANT_AT 0x19971f000UL              // 24B156's shared cache, before the slide
extern const void *_dyld_get_shared_cache_range(size_t *);
static void (*dictation_real)(id,SEL);
static Ivar dictation_queue;
static atomic_uint dictation_passed;
static _Atomic(uint64_t) dictation_last;
static atomic_bool dictation_waiting;

static void dictation_changed(id self,SEL _cmd)
{
    uint64_t now=clock_gettime_nsec_np(CLOCK_UPTIME_RAW),wait=DICTATION_SECONDS*NSEC_PER_SEC;
    uint64_t last=atomic_load(&dictation_last);
    if (atomic_load(&dictation_passed)<DICTATION_FREE || now-last>=wait) {
        atomic_fetch_add(&dictation_passed,1);
        atomic_store(&dictation_last,now);
        dictation_real(self,_cmd);
        return;
    }
    dispatch_queue_t queue=(dispatch_queue_t)object_getIvar(self,dictation_queue);
    if (!queue || atomic_exchange(&dictation_waiting,true)) return;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)(last+wait-now)),queue,^{
        atomic_store(&dictation_last,clock_gettime_nsec_np(CLOCK_UPTIME_RAW));
        atomic_store(&dictation_waiting,false);
        dictation_real(self,_cmd);
    });
}

static bool dictation_hook(void)
{
    Class owner=objc_getClass("AFDictationConnection");
    Method m=owner ? class_getInstanceMethod(owner,sel_registerName("_tellSpeechDelegateAvailabilityChanged")) : NULL;
    const char *type=m ? method_getTypeEncoding(m) : NULL;
    dictation_queue=owner ? class_getInstanceVariable(owner,"_internalQueue") : NULL;
    const char *held=dictation_queue ? ivar_getTypeEncoding(dictation_queue) : NULL;
    if (!type || type[0]!='v' || !held || held[0]!='@') return false;
    dictation_real=(void (*)(id,SEL))method_getImplementation(m);
    method_setImplementation(m,(IMP)dictation_changed);
    return true;
}

// Many apps load AssistantServices only with their first keyboard. Its classes may
// not be there yet when dyld names it, so the main queue looks for them once it runs.
// Never load anything here. dlopen on another thread while an app starts can hold
// one lock of dyld and wait for one of Objective-C, with the main thread the other way
// round. The app then stayed blank until iOS killed it after 20 s (Maps, run 184).
enum { DICTATION_TRIES=10 };
static uintptr_t dictation_image;
static void dictation_try(void *left)
{
    bool good=dictation_hook();
    if (!good && left) {
        dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC),dispatch_get_main_queue(),
                         (void *)((uintptr_t)left-1),dictation_try);
        return;
    }
    if (motion_wanted()) motion_note("dictation: %s",good ? "asked at most every 5 s" : "not found");
}
static void dictation_added(const struct mach_header *image,intptr_t slide)
{
    (void)slide;
    static atomic_bool done;
    if ((uintptr_t)image!=dictation_image || atomic_exchange(&done,true)) return;
    dispatch_async_f(dispatch_get_main_queue(),(void *)DICTATION_TRIES,dictation_try);
}

__attribute__((constructor)) static void coral_dictation_start(void)
{
#ifdef CORAL_DICTATION_TEST
    (void)dictation_added;
    (void)dictation_hook();
#else
    size_t length;
    uintptr_t cache=(uintptr_t)_dyld_get_shared_cache_range(&length);
    if (!cache) return;
    dictation_image=ASSISTANT_AT-0x180000000UL+cache;
    _dyld_register_func_for_add_image(dictation_added);
#endif
}
