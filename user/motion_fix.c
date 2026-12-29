// SPDX-License-Identifier: APSL-2.0
// Linked into SpringBoard's library, whose CoreMotion also follows the
// orientation. See words.h.
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <stdlib.h>
#include "motion_note.h"
#include "words.h"

extern const void *_dyld_get_shared_cache_range(size_t *);

// What backboardd answers to SpringBoard about the phone's orientation and its
// lock. Only with sensors_log=1.
static void ask_backboardd(void *context)
{
    (void)context;
    static int said=-1;
    int (*now)(void)=(int (*)(void))dlsym(RTLD_DEFAULT,"BKHIDServicesGetCurrentDeviceOrientation");
    int (*upright)(void)=(int (*)(void))dlsym(RTLD_DEFAULT,"BKHIDServicesGetNonFlatDeviceOrientation");
    bool (*locked)(int *)=(bool (*)(int *))dlsym(RTLD_DEFAULT,"BKSHIDServicesIsOrientationLockedWithOrientation");
    int to=0,is=now ? now() : -1,up=upright ? upright() : -1,lock=locked ? locked(&to) : -1;
    int all=is*1000+up*100+lock*10+to;
    if (all!=said) motion_note("backboardd says orientation %d, upright %d, locked %d to %d",is,up,lock,to);
    said=all;
}

static void watch_orientation(void)
{
    char args[1024]="";
    size_t size=sizeof(args)-1;
    if (sysctlbyname("kern.bootargs",args,&size,NULL,0) || !strstr(args," sensors_log=1")) return;
    dispatch_source_t timer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,dispatch_queue_create("coral.watch",NULL));
    dispatch_source_set_timer(timer,dispatch_time(DISPATCH_TIME_NOW,30*NSEC_PER_SEC),NSEC_PER_SEC/2,NSEC_PER_SEC/10);
    dispatch_source_set_event_handler_f(timer,ask_backboardd);
    dispatch_resume(timer);
}

__attribute__((constructor)) static void coral_motion_fix(void)
{
    size_t length;
    if (strcmp(getprogname(),"SpringBoard") || !motion_wanted()) return;
    const void *cache=_dyld_get_shared_cache_range(&length);
    if (cache) motion_note("orientation words: %d",coral_words_put(&coral_orientation_words,(uintptr_t)cache-CORAL_CACHE_BASE));
    watch_orientation();
}
