// SPDX-License-Identifier: MIT
// The compass's calibration, kept. An iPhone's sensor processor keeps it. The compass
// that runs without one forgets it with every client: accuracy -1, and no heading until
// the phone has been turned about for half a minute again. Here the last good one goes
// to each new calibrator, through its own function for that and with the sample and the
// attitude that this function wants. locationd writes it down, the apps only read it.
#pragma once
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <mach/mach_time.h>
#include <ptrauth.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include "motion.h"
#include "motion_note.h"
#include "words.h"

#ifndef COMPASS_FILE
#define COMPASS_FILE "/private/var/db/coral-compass"
#endif

// Apple's calibrator, in locationd and again in CoreMotion. Its table's entry for a
// sample is signed with its own address and 0xb6a.
struct compass_code { uint64_t slot,feed,set; uint32_t feed_word,set_word; bool writes; };
typedef void (*calibrator_feed)(void *,const void *,const void *,double *);
typedef void (*calibrator_set)(void *,const void *,const int32_t *,const void *,const void *);
static struct compass_code compass_at;
static uintptr_t compass_slide;
static struct compass_kept compass_kept;

static void compass_write(void *context)
{
    int fd=open(COMPASS_FILE ".new",O_WRONLY|O_CREAT|O_TRUNC,0644);
    bool good=fd>=0 && write(fd,context,sizeof(struct compass_kept))==(ssize_t)sizeof(struct compass_kept) && !fchmod(fd,0644);
    if (fd>=0) good=!close(fd) && good;
    good=good && !rename(COMPASS_FILE ".new",COMPASS_FILE);
    motion_note("compass calibration %s",good ? "kept" : "not kept");
    free(context);
}

static void compass_read(void)
{
    struct compass_kept k;
    int fd=open(COMPASS_FILE,O_RDONLY);
    if (fd<0) return;
    if (read(fd,&k,sizeof(k))==(ssize_t)sizeof(k) && compass_sound(&k)) compass_kept=k;
    close(fd);
}

// One sample for the calibrator, on the compass's own thread.
static void compass_feed(void *calibrator,const void *sample,const void *attitude,double *more)
{
    static void *last;
    static uint64_t fed;
    static mach_timebase_info_data_t base;
    if (!base.denom) mach_timebase_info(&base);
    uint64_t now=mach_absolute_time()*base.numer/base.denom;
    bool fresh=calibrator!=last || now-fed>NSEC_PER_SEC/2;
    last=calibrator;
    fed=now;
    ((calibrator_feed)(compass_at.feed+compass_slide))(calibrator,sample,attitude,more);
    struct compass_kept is={.version=COMPASS_KEPT};
    memcpy(&is.level,(uint8_t *)calibrator+0x14,sizeof(is.level));
    memcpy(is.bias,(uint8_t *)calibrator+0x48,sizeof(is.bias));
    if (fresh && !is.level && sample && attitude) {
        compass_read();
        if (!compass_sound(&compass_kept)) return;
        struct { uint64_t table; float v[3]; } offset={0,{compass_kept.bias[0],compass_kept.bias[1],compass_kept.bias[2]}};
        ((calibrator_set)(compass_at.set+compass_slide))(calibrator,&offset,&compass_kept.level,sample,attitude);
        motion_note("compass calibration restored");
    } else if (compass_better(&compass_kept,&is)) {
        compass_kept=is;
        struct compass_kept *copy=compass_at.writes ? malloc(sizeof(*copy)) : NULL;
        if (!copy) return;
        *copy=is;
        dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_UTILITY,0),copy,compass_write);
    }
}

static bool compass_start(const struct compass_code *code,uintptr_t slide)
{
    // The second word of both functions, so another build is left alone.
    void **slot=(void **)(code->slot+slide);
    if (((const uint32_t *)(code->feed+slide))[1]!=code->feed_word || ((const uint32_t *)(code->set+slide))[1]!=code->set_word ||
        (uintptr_t)ptrauth_strip(*slot,ptrauth_key_function_pointer)!=code->feed+slide) return false;
    compass_at=*code;
    compass_slide=slide;
    void *ours=ptrauth_auth_and_resign((void *)compass_feed,ptrauth_key_function_pointer,0,
        ptrauth_key_function_pointer,ptrauth_blend_discriminator(slot,0xb6a));
    vm_address_t page=(vm_address_t)slot&~(vm_page_size-1);
    if (vm_protect(mach_task_self(),page,vm_page_size,false,VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY)) return false;
    *slot=ours;
    return !vm_protect(mach_task_self(),page,vm_page_size,false,VM_PROT_READ);
}
