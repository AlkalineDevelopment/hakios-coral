// SPDX-License-Identifier: MIT
// Observe only this process, on the existing phone-only SpringBoard path.
// No explicit suspend or UI calls. XNU briefly stops the thread for
// thread_get_state. The separate CPU ledger needs no stack reads.
#import <Foundation/Foundation.h>
#include <dispatch/dispatch.h>
#include <mach/mach.h>
#include <mach/thread_status.h>
#include <pthread.h>
#include <ptrauth.h>
#include <sys/sysctl.h>
#include "coral_launch.h"

extern const void *_dyld_get_shared_cache_range(size_t *);
static unsigned flags,turns,main_tid;
static mach_port_t main_port;
static uintptr_t bottom,top,cache;
static size_t span;

static void pulse(void *unused)
{
    (void)unused;
    __atomic_fetch_add(&turns,1,__ATOMIC_RELAXED);
    if (!(__atomic_load_n(&flags,__ATOMIC_RELAXED)&CORAL_LAUNCH_ACTIVE))
        dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW,2*NSEC_PER_SEC),
            dispatch_get_main_queue(),NULL,pulse);
}

static void frame(struct coral_launch_sample *s,uintptr_t pc)
{
    if (!cache || pc<cache || pc-cache>=span || ((pc-cache)&3) ||
        (pc-cache)/4>=UINT32_MAX || s->frames>=CORAL_LAUNCH_DEPTH) return;
    unsigned index=(unsigned)((pc-cache)/4);
    if (!s->frames || index!=s->word[s->frames-1]) s->word[s->frames++]=index;
}

static void sample(void *unused)
{
    (void)unused;
    static unsigned index;
    struct coral_launch_sample s={.version=1,.index=++index,.main_tid=main_tid,
        .flags=__atomic_load_n(&flags,__ATOMIC_RELAXED),
        .turns=__atomic_load_n(&turns,__ATOMIC_RELAXED)};
    if (main_port && main_port!=pthread_mach_thread_np(pthread_self())) {
        arm_thread_state64_t state={0};
        mach_msg_type_number_t count=ARM_THREAD_STATE64_COUNT;
        s.error=thread_get_state(main_port,ARM_THREAD_STATE64,(thread_state_t)&state,&count);
        if (!s.error && count==ARM_THREAD_STATE64_COUNT) {
            frame(&s,arm_thread_state64_get_pc(state));
            // Without this flag the first word can be a return address.
            if (s.frames) s.flags|=CORAL_LAUNCH_PC;
            frame(&s,arm_thread_state64_get_lr(state));
            uintptr_t fp=arm_thread_state64_get_fp(state);
            // A running thread can move. Validate and copy only one frame
            // record at a time, abandoning a partial walk on any mismatch.
            for (unsigned i=0;i<32 && s.frames<CORAL_LAUNCH_DEPTH;i++) {
                uintptr_t pair[2];
                vm_size_t got=0;
                if (fp<bottom || fp>=top || top-fp<sizeof(pair) || (fp&15)) break;
                if (vm_read_overwrite(mach_task_self(),fp,sizeof(pair),
                        (vm_address_t)pair,&got)!=KERN_SUCCESS || got!=sizeof(pair)) break;
                frame(&s,(uintptr_t)ptrauth_strip((void *)pair[1],ptrauth_key_return_address));
                if (pair[0]<=fp) break;
                fp=pair[0];
            }
        }
    } else s.error=KERN_INVALID_ARGUMENT;
    (void)sysctlbyname(CORAL_LAUNCH_LOG,NULL,NULL,&s,sizeof(s));
    if (!(s.flags&CORAL_LAUNCH_ACTIVE)) {
        dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW,2*NSEC_PER_SEC),
            dispatch_get_global_queue(QOS_CLASS_UTILITY,0),NULL,sample);
    } else if (main_port) {
        mach_port_deallocate(mach_task_self(),main_port);
    }
}

__attribute__((constructor)) static void coral_launch_start(void)
{
    if (pthread_main_np()) {
        uint64_t tid=0;
        if (!pthread_threadid_np(NULL,&tid) && tid<=UINT32_MAX) main_tid=(unsigned)tid;
        main_port=mach_thread_self();
        top=(uintptr_t)pthread_get_stackaddr_np(pthread_self());
        size_t size=pthread_get_stacksize_np(pthread_self());
        bottom=size<=top ? top-size : top;
        flags|=CORAL_LAUNCH_MAIN;
    }
    cache=(uintptr_t)_dyld_get_shared_cache_range(&span);
    if (cache && span) flags|=CORAL_LAUNCH_CACHE;
    // Identify the main thread even if the utility queue starts late.
    // Index zero carries no stack and makes no call to thread_get_state.
    if (main_tid) {
        struct coral_launch_sample start={.version=1,.flags=flags,.main_tid=main_tid};
        (void)sysctlbyname(CORAL_LAUNCH_LOG,NULL,NULL,&start,sizeof(start));
    }
    @autoreleasepool {
        NSNotificationCenter *nc=[NSNotificationCenter defaultCenter];
        [nc addObserverForName:@"UIApplicationDidFinishLaunchingNotification"
            object:nil queue:nil usingBlock:^(NSNotification *note) {
                (void)note;
                __atomic_fetch_or(&flags,CORAL_LAUNCH_FINISHED,__ATOMIC_RELAXED);
            }];
        [nc addObserverForName:@"UIApplicationDidBecomeActiveNotification"
            object:nil queue:nil usingBlock:^(NSNotification *note) {
                (void)note;
                __atomic_fetch_or(&flags,CORAL_LAUNCH_ACTIVE,__ATOMIC_RELAXED);
            }];
    }
    dispatch_async_f(dispatch_get_main_queue(),NULL,pulse);
    dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC),
        dispatch_get_global_queue(QOS_CLASS_UTILITY,0),NULL,sample);
}
