// SPDX-License-Identifier: MIT
// The little of XNU that HakiOS's drivers under test call, for the Mac. Force
// included. Threads are pthreads. Time runs SPEED times as fast as the clock,
// so that a wait of ten seconds is a quarter of one.
#pragma once
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define SHIM_READY 1    // From here on the kernel's headers are empty, see test_media.py
#undef __unused
#undef __printflike
#undef __offsetof
#undef __DECONST
#define KERNEL 1
#define HAKIOS_MMIO_TEST 1
#define FAKEKERNEL_H 1
#define SPEED 40
#define __unused __attribute__((unused))
#define __printflike(a,b) __attribute__((format(printf,a,b)))
#define __offsetof offsetof
#define __DECONST(type,var) ((type)(uintptr_t)(const void *)(var))
#ifndef MIN
#define MIN(a,b) ((a)<(b) ? (a) : (b))
#define MAX(a,b) ((a)>(b) ? (a) : (b))
#endif
typedef uintptr_t vm_offset_t,vm_size_t;
typedef int kern_return_t,wait_result_t;
typedef pthread_t thread_t;
typedef struct vnode *vnode_t;
typedef struct { pthread_mutex_t m; } lck_mtx_t;
#define KERN_SUCCESS 0
#define NSEC_PER_USEC 1000ull
#define NSEC_PER_MSEC 1000000ull
#define NSEC_PER_SEC 1000000000ull
#define PAGE_SIZE 16384
#define Z_WAITOK 0
#define Z_ZERO 0
#define KMA_KOBJECT 0
#define KMA_ZERO 0
#define KMA_DATA 0
#define VM_KERN_MEMORY_IOKIT 0
#define VM_WIMG_WCOMB 1
#define VM_WIMG_IO 2
#define SInt32 int32_t
#define UInt32 uint32_t
#define LCK_GRP_DECLARE(g,n) __unused int g
#define LCK_MTX_DECLARE(l,g) lck_mtx_t l={PTHREAD_MUTEX_INITIALIZER}
#define lck_mtx_lock(l) pthread_mutex_lock(&(l)->m)
#define lck_mtx_unlock(l) pthread_mutex_unlock(&(l)->m)
#define kalloc_data(n,f) calloc(1,(n))
#define kfree_data(p,n) free(p)
#define os_atomic_load(p,o) __atomic_load_n(p,__ATOMIC_SEQ_CST)
#define os_atomic_inc(p,o) __atomic_add_fetch(p,1,__ATOMIC_SEQ_CST)
#define OSIncrementAtomic(p) __atomic_fetch_add(p,1,__ATOMIC_SEQ_CST)
#define OSBitOrAtomic(m,p) __atomic_fetch_or(p,(m),__ATOMIC_SEQ_CST)
#define OSBitAndAtomic(m,p) __atomic_fetch_and(p,(m),__ATOMIC_SEQ_CST)
#define current_thread() pthread_self()
#define thread_deallocate(t) ((void)(t))
#define kmem_alloc(map,at,n,flags,tag) (*(at)=(vm_offset_t)aligned_alloc(PAGE_SIZE,((n)+PAGE_SIZE-1)&~(PAGE_SIZE-1ul)),memset((void *)*(at),0,(n)),0)
#define kmem_free(map,at,n) free((void *)(at))
#define absolutetime_to_nanoseconds(t,to) (*(to)=(t))
#define nanoseconds_to_absolutetime(n,to) (*(to)=(n))

static inline uint64_t mach_absolute_time_shim(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW)*SPEED; }
#define mach_absolute_time mach_absolute_time_shim
static inline void delay_for_interval(uint32_t n,uint64_t scale)
{
    uint64_t ns=n*scale/SPEED;
    nanosleep(&(struct timespec){(time_t)(ns/NSEC_PER_SEC),(long)(ns%NSEC_PER_SEC)},NULL);
}
#define delay(us) delay_for_interval((uint32_t)(us),NSEC_PER_USEC)

struct shim_start { void (*fn)(void *,wait_result_t); void *arg; };
static inline void *shim_run(void *p) { struct shim_start s=*(struct shim_start *)p; free(p); s.fn(s.arg,0); return NULL; }
static inline int kernel_thread_start(void (*fn)(void *,wait_result_t),void *arg,thread_t *t)
{
    struct shim_start *s=malloc(sizeof(*s));
    *s=(struct shim_start){fn,arg};
    if (pthread_create(t,NULL,shim_run,s)) return 5;
    return pthread_detach(*t);
}

// Waiting for something and waking whoever waits, as assert_wait() and thread_block() do it
// together: nothing that is woken between the two is lost.
#define THREAD_UNINT 0
#define THREAD_AWAKENED 0
#define THREAD_CONTINUE_NULL NULL
#define OSMemoryBarrier() __sync_synchronize()
typedef const volatile void *event_t;
static pthread_mutex_t shim_wait_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t shim_wait_ring=PTHREAD_COND_INITIALIZER;
static struct shim_waiter { event_t event; bool woken; struct shim_waiter *next; } *shim_waiters;
static _Thread_local struct shim_waiter shim_me;
static _Thread_local struct timespec shim_until;
static unsigned shim_blocks;                                // How often a thread slept so
static inline void shim_wait_end(void)
{
    for (struct shim_waiter **p=&shim_waiters;*p;p=&(*p)->next) if (*p==&shim_me) { *p=shim_me.next; break; }
    shim_me.event=NULL;
}
static inline wait_result_t assert_wait_timeout(event_t event,int how,uint32_t n,uint64_t scale)
{
    (void)how;
    clock_gettime(CLOCK_REALTIME,&shim_until);
    uint64_t ns=(uint64_t)shim_until.tv_nsec+n*scale/SPEED;
    shim_until.tv_sec+=(time_t)(ns/NSEC_PER_SEC);
    shim_until.tv_nsec=(long)(ns%NSEC_PER_SEC);
    pthread_mutex_lock(&shim_wait_lock);
    assert(!shim_me.event);
    shim_me=(struct shim_waiter){event,false,shim_waiters};
    shim_waiters=&shim_me;
    pthread_mutex_unlock(&shim_wait_lock);
    return 0;
}
static inline void clear_wait(thread_t t,int why)
{
    (void)t; (void)why;
    pthread_mutex_lock(&shim_wait_lock);
    shim_wait_end();
    pthread_mutex_unlock(&shim_wait_lock);
}
static inline wait_result_t thread_block(void *then)
{
    (void)then;
    pthread_mutex_lock(&shim_wait_lock);
    shim_blocks++;
    while (!shim_me.woken && pthread_cond_timedwait(&shim_wait_ring,&shim_wait_lock,&shim_until)!=ETIMEDOUT) { }
    shim_wait_end();
    pthread_mutex_unlock(&shim_wait_lock);
    return 0;
}
static inline void thread_wakeup(event_t event)
{
    pthread_mutex_lock(&shim_wait_lock);
    for (struct shim_waiter *w=shim_waiters;w;w=w->next) if (w->event==event) w->woken=true;
    pthread_cond_broadcast(&shim_wait_ring);
    pthread_mutex_unlock(&shim_wait_lock);
}

static unsigned shim_small;                                 // Threads bound to the small cores
__attribute__((weak)) void thread_set_thread_name(thread_t t,const char *name);
__attribute__((weak)) void thread_set_thread_name(thread_t t,const char *name) { (void)t; assert(name[0]); }
static inline kern_return_t thread_soft_bind_pset_type(thread_t t,char kind) { (void)t; assert(kind=='E'); shim_small++; return KERN_SUCCESS; }

int thread_terminate(thread_t t);
int thread_terminate(thread_t t) { (void)t; pthread_exit(NULL); }

// The boot arguments a test sets, as "name=1 other=2".
static const char *boot_args="";
static inline bool PE_parse_boot_argn(const char *name,void *to,int bytes)
{
    size_t n=strlen(name);
    for (const char *p=boot_args;(p=strstr(p,name));p+=n) {
        if ((p!=boot_args && p[-1]!=' ') || p[n]!='=') continue;
        uint32_t v=(uint32_t)strtoul(p+n+1,NULL,0);
        memcpy(to,&v,(size_t)MIN(bytes,4));
        return true;
    }
    return false;
}

// What the driver prints goes to a file, so that a test can look into it. A
// result goes to the real output.
static char shim_log[1<<20];
static int shim_out=-1;
static FILE *shim_file;
__attribute__((constructor)) static void shim_begin(void)
{
    shim_out=dup(1);
    shim_file=tmpfile();
    assert(shim_out>=0 && shim_file && dup2(fileno(shim_file),1)==1);
    setvbuf(stdout,NULL,_IOLBF,0);
}
static inline bool said(const char *text)
{
    fflush(stdout);
    ssize_t n=pread(fileno(shim_file),shim_log,sizeof(shim_log)-1,0);
    shim_log[n>0 ? n : 0]=0;
    return strstr(shim_log,text)!=NULL;
}
void loader_log_putc(char c);
void loader_log_putc(char c) { (void)c; }
void loader_log_line(const char *s);
void loader_log_line(const char *s) { (void)s; }
#define ml_get_interrupts_enabled() true
#define NEED(x) do { if (!(x)) { (void)said(""); fputs(shim_log,stderr); fprintf(stderr,"%s:%d: not so: %s\n",__FILE__,__LINE__,#x); _exit(1); } } while (0)
#define UNTIL(x) do { for (unsigned i_=0;!(x) && i_<20000;i_++) usleep(1000); NEED(x); } while (0)
#define PASS(...) do { dprintf(shim_out,__VA_ARGS__); _exit(0); } while (0)
