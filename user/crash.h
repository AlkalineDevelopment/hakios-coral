// SPDX-License-Identifier: MIT
// In builds with a log: where a process was when it crashed, as notes for phone-usb log.
// Addresses are given as in the shared cache on disk (without this start's shift) or from
// the start of a library, with the nearest name dladdr knows. The process then ends as it
// would have.
#pragma once
#include <dlfcn.h>
#include <mach/mach.h>
#include <pthread.h>
#include <signal.h>
#include <sys/ucontext.h>
#include "motion_note.h"

extern intptr_t _dyld_get_image_vmaddr_slide(uint32_t index);
extern const void *_dyld_get_shared_cache_range(size_t *length);
static uintptr_t crash_plain(uintptr_t a) { return a&0x7fffffffffull; }        // Without a signature
static void crash_place(const char *what,unsigned n,uintptr_t a)
{
    size_t length=0;
    Dl_info in={0};
    const uintptr_t cache=(uintptr_t)_dyld_get_shared_cache_range(&length);
    const bool shared=cache && a>=cache && a-cache<length;
    (void)dladdr((void *)a,&in);
    const char *file=in.dli_fname ? strrchr(in.dli_fname,'/') : NULL;
    motion_note("crash: %s %u: %#lx %s+%#lx %.80s+%lu",what,n,shared ? (unsigned long)(a-cache+0x180000000ul) : (unsigned long)a,
                file ? file+1 : "?",(unsigned long)(a-(uintptr_t)in.dli_fbase),in.dli_sname ? in.dli_sname : "",
                in.dli_saddr ? (unsigned long)(a-(uintptr_t)in.dli_saddr) : 0ul);
}
static void crash_said(int number,siginfo_t *info,void *context)
{
    static int once;
    const ucontext_t *u=context;
    if (!__atomic_exchange_n(&once,1,__ATOMIC_RELAXED) && u && u->uc_mcontext) {
        const arm_thread_state64_t *s=&u->uc_mcontext->__ss;
        char name[64]="";
        (void)pthread_getname_np(pthread_self(),name,sizeof(name));
        motion_note("crash: signal %d at %p in thread \"%s\"",number,info ? info->si_addr : NULL,name);
        crash_place("pc",0,crash_plain((uintptr_t)arm_thread_state64_get_pc(*s)));
        crash_place("lr",0,crash_plain((uintptr_t)arm_thread_state64_get_lr(*s)));
        for (unsigned i=0;i<8;i+=4) motion_note("crash: x%u %#llx %#llx %#llx %#llx",i,s->__x[i],s->__x[i+1],s->__x[i+2],s->__x[i+3]);
        uintptr_t frame=crash_plain((uintptr_t)arm_thread_state64_get_fp(*s));
        for (unsigned n=1;n<24 && frame && !(frame&7);n++) {
            uintptr_t two[2]={0,0};
            vm_size_t got=0;
            if (vm_read_overwrite(mach_task_self(),frame,sizeof(two),(vm_address_t)two,&got)!=KERN_SUCCESS || got!=sizeof(two)) break;
            crash_place("from",n,crash_plain(two[1]));
            if (crash_plain(two[0])<=frame) break;
            frame=crash_plain(two[0]);
        }
    }
    signal(number,SIG_DFL);             // Back to the same instruction, and then as ever
}
static void crash_watch(void)
{
    static uint8_t room[65536];
    const stack_t other={.ss_sp=room,.ss_size=sizeof(room)};
    const struct sigaction to={.sa_sigaction=crash_said,.sa_flags=SA_SIGINFO|SA_ONSTACK};
    static const int numbers[]={SIGBUS,SIGSEGV,SIGILL,SIGTRAP,SIGABRT};
    (void)sigaltstack(&other,NULL);     // For the first thread. The others use their own stack
    for (unsigned i=0;i<sizeof(numbers)/sizeof(numbers[0]);i++) (void)sigaction(numbers[i],&to,NULL);
}
