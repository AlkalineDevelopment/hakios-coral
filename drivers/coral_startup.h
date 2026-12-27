// SPDX-License-Identifier: APSL-2.0
// Timed Coral RAM trial only. This is a diagnostic console, never an app frame.
// Included once from bsd/dev/board/drivers.c.
#pragma once
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/proc_internal.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <console/video_console.h>
#include "kernel.h"
#include "coral_boot_log.h"

#define WIDTH 1440u
#define HEIGHT 3040u
#include "coral_glyphs.h"

extern struct vc_info vinfo;
static LCK_GRP_DECLARE(coral_view_group,"coral-view");
static LCK_MTX_DECLARE(coral_view_lock,&coral_view_group);
static unsigned coral_listening, coral_seen, coral_misses;
static uint64_t coral_first_miss;
static uint64_t coral_view_start;
static bool coral_cleared;

void coral_startup_line(const char *line);
void coral_startup_miss(uint64_t block);
void coral_startup_close(void);

void coral_startup_line(const char *line)
{
    if (!__atomic_load_n(&coral_listening,__ATOMIC_RELAXED)) return;
    unsigned event=coral_boot_event_for(line);
    if (event) __atomic_fetch_or(&coral_seen,event,__ATOMIC_RELEASE);
}

void coral_startup_miss(uint64_t block)
{
    if (!__atomic_load_n(&coral_listening,__ATOMIC_RELAXED)) return;
    uint64_t empty=0;
    __atomic_compare_exchange_n(&coral_first_miss,&empty,block+1,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED);
    __atomic_fetch_add(&coral_misses,1,__ATOMIC_RELEASE);
}

// Wait out an in-progress refresh before the first IOSurface is drawn. No
// subsequent refresh can touch the buffer once the compositor owns it.
void coral_startup_close(void)
{
    if (!__atomic_exchange_n(&coral_listening,0,__ATOMIC_ACQ_REL)) return;
    lck_mtx_lock(&coral_view_lock);
    lck_mtx_unlock(&coral_view_lock);
}

struct coral_tasks { unsigned springboard, backboard, total; };
static int coral_task(proc_t proc, void *arg)
{
    struct coral_tasks *tasks=arg;
    const char *name=proc_best_name(proc);
    tasks->total++;
    if (!strcmp(name,"SpringBoard")) tasks->springboard=(unsigned)proc_pid(proc);
    if (!strcmp(name,"backboardd")) tasks->backboard=(unsigned)proc_pid(proc);
    return PROC_RETURNED;
}

static void coral_row(volatile uint32_t *fb, unsigned y, const char *key,
                      const char *value, uint32_t colour)
{
    label(fb,SIDE,y,10,WHITE,key);
    fill(fb,838,y,580,74,DARK);
    label(fb,840,y,10,colour,value);
}

static void coral_number(volatile uint32_t *fb, unsigned y, const char *key,
                         unsigned value, bool show, uint32_t colour)
{
    char num[16];
    snprintf(num,sizeof(num),"%u",value);
    coral_row(fb,y,key,show ? num : "--",show ? colour : MUTED);
}

static void coral_refresh(struct coral_tasks tasks)
{
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time()-coral_view_start,&ns);
    unsigned sec=(unsigned)(ns/NSEC_PER_SEC);
    unsigned seen=__atomic_load_n(&coral_seen,__ATOMIC_ACQUIRE);
    unsigned misses=__atomic_load_n(&coral_misses,__ATOMIC_ACQUIRE);
    uint64_t first=__atomic_load_n(&coral_first_miss,__ATOMIC_RELAXED);
    static unsigned prev=~0u, prev_sb, prev_bb, prev_misses;
    if (prev!=seen || tasks.springboard!=prev_sb || tasks.backboard!=prev_bb ||
        misses!=prev_misses) {
        printf("CORAL TRACE seconds=%u events=%u sb=%u bb=%u misses=%u first=%llu\n",
               sec,seen,tasks.springboard,tasks.backboard,misses,first ? first-1 : 0);
        prev=seen; prev_sb=tasks.springboard; prev_bb=tasks.backboard; prev_misses=misses;
    }

    lck_mtx_lock(&coral_view_lock);
    if (__atomic_load_n(&coral_listening,__ATOMIC_ACQUIRE) && vinfo.v_baseaddr &&
        vinfo.v_physaddr==0x9c400000 && vinfo.v_width==WIDTH && vinfo.v_height==HEIGHT &&
        vinfo.v_depth==32 && vinfo.v_rowbytes==WIDTH*4) {
        volatile uint32_t *fb=(volatile uint32_t *)vinfo.v_baseaddr;
        if (!coral_cleared) {
            PE_initialize_console(NULL,kPEGraphicsMode);
            PE_initialize_console(NULL,kPEReleaseScreen);
            fill(fb,0,0,WIDTH,HEIGHT,DARK);
            label(fb,SIDE,395,12,MINT,"XNU STARTUP LOG");
            fill(fb,SIDE,550,WIDTH-2*SIDE,5,MUTED);
            coral_cleared=true;
        }
        const char *keys[]={"OS FILES","LAUNCHD","CACHE SENT","EARLY BOOT"};
        for (unsigned i=0; i<4; i++) {
            bool found=(seen&(1u<<i))!=0;
            const char *value=i==0 ? "15/15" : "SEEN";
            coral_row(fb,680+i*175,keys[i],found ? value : "--",found ? MINT : MUTED);
        }
        coral_number(fb,1440,"SB PID",tasks.springboard,tasks.springboard!=0,MINT);
        coral_number(fb,1615,"BB PID",tasks.backboard,tasks.backboard!=0,MINT);
        coral_number(fb,1790,"PROCESSES",tasks.total,true,WHITE);
        coral_number(fb,2020,"APFS MISSES",misses,true,misses ? AMBER : MINT);
        coral_number(fb,2195,"FIRST BLOCK",(unsigned)(first-1),first!=0,AMBER);
        coral_number(fb,2425,"ELAPSED S",sec,true,WHITE);
    }
    lck_mtx_unlock(&coral_view_lock);
}

static void coral_view(void *arg, wait_result_t result)
{
#pragma unused(arg,result)
    while (__atomic_load_n(&coral_listening,__ATOMIC_ACQUIRE)) {
        delay_for_interval(2,NSEC_PER_SEC);
        if (!__atomic_load_n(&coral_listening,__ATOMIC_ACQUIRE)) break;
        struct coral_tasks tasks={0};
        proc_iterate(PROC_ALLPROCLIST,coral_task,&tasks,NULL,NULL);
        coral_refresh(tasks);
    }
    thread_terminate(current_thread());
}

static void coral_startup_init(void)
{
    uint32_t seconds=0;
    const struct hakios_board *board=hakios_board();
    if (!CONFIG_SPARSE_IMAGE || !board || strcmp(board->name,"coral") ||
        strcmp(board->soc,"sm8150") ||
        !PE_parse_boot_argn("coral_reset_after",&seconds,sizeof(seconds)) ||
        seconds<30 || seconds>240) return;
    coral_view_start=mach_absolute_time();
    __atomic_store_n(&coral_listening,1,__ATOMIC_RELEASE);
    thread_t thread;
    if (kernel_thread_start(coral_view,NULL,&thread)==KERN_SUCCESS) thread_deallocate(thread);
    else coral_startup_close();
}
