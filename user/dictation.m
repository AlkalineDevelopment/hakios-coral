// SPDX-License-Identifier: APSL-2.0
// Inserted into Spotlight alone. This phone has neither speech files nor a
// network, so AssistantServices never keeps an answer about dictation. Each
// answer counts as a change, UIKit builds the keyboard's dock again and asks
// again: one core at 100% for as long as the search field was up (run 119).
// Pass three changes on, then one in five seconds, and always the last one.
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach/mach_time.h>
#include <stdatomic.h>
#include <time.h>
#include "hook.h"

enum { DICTATION_FREE=3, DICTATION_SECONDS=5 };
static void (*dictation_real)(id,SEL);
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
    if (atomic_exchange(&dictation_waiting,true)) return;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)(last+wait-now)),
                   dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{
        atomic_store(&dictation_last,clock_gettime_nsec_np(CLOCK_UPTIME_RAW));
        atomic_store(&dictation_waiting,false);
        dictation_real(self,_cmd);
    });
}

__attribute__((constructor)) static void coral_dictation_start(void)
{
    if (strcmp(getprogname(),"Spotlight")) return;
#ifndef CORAL_DICTATION_TEST
    (void)dlopen("/System/Library/PrivateFrameworks/AssistantServices.framework/AssistantServices",RTLD_LAZY);
#endif
    Method m=coral_method("AFDictationConnection",false,"_tellSpeechDelegateAvailabilityChanged");
    const char *type=m ? method_getTypeEncoding(m) : NULL;
    if (!type || type[0]!='v') return;
    dictation_real=(void (*)(id,SEL))method_getImplementation(m);
    method_setImplementation(m,(IMP)dictation_changed);
    coral_display_notify(CORAL_DICTATION_STARTED);
}
