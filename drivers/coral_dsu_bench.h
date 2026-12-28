// SPDX-License-Identifier: APSL-2.0
// One PID 1, one fixed trace, no raw device API or user-supplied offsets.
#pragma once
#include <kern/kalloc.h>
#include <kern/clock.h>
#include <mach/vm_param.h>
#include "coral_bench.h"
#include "coral_bench_data.h"

extern uint32_t memorystatus_available_pages;
extern uint64_t coral_mount_ticks,coral_writer_ticks;
extern void coral_bench_heat(struct coral_bench_report *);
static struct coral_bench_report diagnostic;
static uint64_t mount_begin,writer_begin,ram_begin;
static uint8_t *bench_slabs[DSU_SLABS],bench_buffer[DSU_PAGE];

static unsigned bench_available(void)
{
    return ((uint64_t)__atomic_load_n(&memorystatus_available_pages,__ATOMIC_RELAXED)*PAGE_SIZE)>>20;
}

static void bench_detach(void)
{
    lck_mtx_lock(&coral_storage_lock);
    dsu_select_cache(NULL);
    port.measure=false;
    lck_mtx_unlock(&coral_storage_lock);
    for (unsigned i=0;i<DSU_SLABS;i++) {
        if (bench_slabs[i]) kfree_data(bench_slabs[i],DSU_SLAB_BYTES);
    }
}

static unsigned bench_allocate(void)
{
    if (bench_available()<2048) return 11;
    for (unsigned i=0;i<DSU_SLABS;i++) {
        if (bench_available()<1024) return 12;
        bench_slabs[i]=kalloc_data(DSU_SLAB_BYTES,Z_WAITOK|Z_ZERO);
        if (!bench_slabs[i]) return 13;
    }
    diagnostic.allocated_mib=bench_available();
    return 0;
}

static unsigned bench_replay(unsigned index)
{
    struct coral_pass *p=&diagnostic.pass[index];
    bool large=index==1 || index==2;
    SHA256_CTX digest;
    SHA256_Init(&digest);
    uint64_t elapsed=0;
    lck_mtx_lock(&coral_storage_lock);
    dsu_select_cache(large ? bench_slabs : NULL);
    uint64_t check=dsu_stats.verify,clear=port.clear_ticks,wait=port.doorbell_ticks;
    unsigned filled=port.report.verified;
    port.measure=true;
    lck_mtx_unlock(&coral_storage_lock);
    // Release the mutex between requests, as the block adapter does. The
    // independent output digest is intentionally outside the read timer.
    for (unsigned i=0;i<diagnostic.pages;i++) {
        if (bench_pages[i]>=DSU_PAGES) return 21;
        uint64_t t=coral_ticks();
        lck_mtx_lock(&coral_storage_lock);
        int error=dsu_read_locked(bench_buffer,(uint64_t)bench_pages[i]*DSU_PAGE,DSU_PAGE);
        lck_mtx_unlock(&coral_storage_lock);
        elapsed+=coral_ticks()-t;
        if (error) return 100+port.report.result;
        SHA256_Update(&digest,bench_buffer,DSU_PAGE);
    }
    uint8_t out[32];
    SHA256_Final(out,&digest);
    lck_mtx_lock(&coral_storage_lock);
    p->fills=port.report.verified-filled;
    p->ms=(uint32_t)(elapsed/19200);
    p->verify_ms=(uint32_t)((dsu_stats.verify-check)/19200);
    p->clear_ms=(uint32_t)((port.clear_ticks-clear)/19200);
    p->wait_ms=(uint32_t)((port.doorbell_ticks-wait)/19200);
    lck_mtx_unlock(&coral_storage_lock);
    if (memcmp(out,bench_expected,sizeof(out))) return 22;
    if (p->fills!=(unsigned)(large ? BENCH_BIG : BENCH_SMALL)) return 23;
    p->ok=1;
    return 0;
}

static unsigned bench_us(uint64_t ticks)
{
    uint64_t ns=0;
    absolutetime_to_nanoseconds(ticks,&ns);
    return (unsigned)(ns/1000);
}

static unsigned bench_step(unsigned phase)
{
    if (!dsu_available || !diagnostic.guard || diagnostic.mode!=2) return 10;
    if (phase==1) {
        diagnostic.pages=sizeof(bench_pages)/sizeof(*bench_pages);
        diagnostic.free_mib=bench_available();
        uint64_t q=coral_dsu_sweep();
        for (unsigned i=0;i<4;i++) diagnostic.q[i]=(q>>(16*i))&65535;
        if (!diagnostic.q[3]) return 14;
        mount_begin=__atomic_load_n(&coral_mount_ticks,__ATOMIC_RELAXED);
        writer_begin=__atomic_load_n(&coral_writer_ticks,__ATOMIC_RELAXED);
        ram_begin=mach_absolute_time();
        return 0;
    }
    if (phase==2) {
        diagnostic.ram_us=bench_us(mach_absolute_time()-ram_begin);
        diagnostic.mount_us=bench_us(__atomic_load_n(&coral_mount_ticks,__ATOMIC_RELAXED)-mount_begin);
        diagnostic.writer_us=bench_us(__atomic_load_n(&coral_writer_ticks,__ATOMIC_RELAXED)-writer_begin);
        uint64_t t=coral_ticks();
        unsigned error=bench_allocate();
        diagnostic.setup_ms=(unsigned)((coral_ticks()-t)/19200);
        return error;
    }
    return bench_replay(phase-3);
}

static int coral_bench_handler SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp,arg1,arg2)
    static unsigned busy;
    uint32_t enabled=0,phase;
    if (!req->p || proc_pid(req->p)!=1 || !PE_parse_boot_argn("coral_bench",&enabled,sizeof(enabled)) ||
        enabled!=1 || !req->oldptr || req->oldlen!=sizeof(diagnostic) ||
        !req->newptr || req->newlen!=sizeof(phase)) return EPERM;
    int error=SYSCTL_IN(req,&phase,sizeof(phase));
    if (error) return error;
    if (__atomic_exchange_n(&busy,1,__ATOMIC_ACQUIRE)) return EBUSY;
    if (diagnostic.error || phase!=diagnostic.phase+1 || phase>6) error=EINVAL;
    else {
        diagnostic.phase=phase;
        coral_bench_heat(&diagnostic);
        diagnostic.error=bench_step(phase);
        coral_bench_heat(&diagnostic);
        if (phase==6 || diagnostic.error) bench_detach();
        error=SYSCTL_OUT(req,&diagnostic,sizeof(diagnostic));
        if (error && phase<6 && !diagnostic.error) {
            diagnostic.error=15;
            bench_detach();
        }
    }
    __atomic_store_n(&busy,0,__ATOMIC_RELEASE);
    return error;
}
SYSCTL_PROC(_kern_hakios, OID_AUTO, coral_bench, CTLTYPE_OPAQUE | CTLFLAG_RW | CTLFLAG_LOCKED,
    NULL,0,coral_bench_handler,"S,coral_bench_report","One read-only DSU replay");
