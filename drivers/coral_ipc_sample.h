// SPDX-License-Identifier: APSL-2.0
// Compiled inside Mach's task.c. Sample user special-reply IPC only.
// All values are scalar observations. Never keep a port, kmsg or task.
#pragma once
#include <ipc/ipc_port.h>
#include <kern/block_hint.h>
#include "coral_flow.h"

void coral_reply_begin(ipc_port_t dest,uint32_t msg);
void coral_reply_end(thread_t self,mach_msg_return_t result);
void coral_ulock_note(uint64_t tid,uint64_t owner,uint32_t opcode,uint64_t deadline);
extern unsigned coral_current_syscall(thread_t thread);

// A thread ID remains unique. Hash collisions can lose a measurement,
// never wait for a lock on the Mach message path.
struct coral_reply_slot {
    uint64_t route; // thread, receiver
    uint64_t call;  // thread, message ID
    uint64_t caller; // thread, sender PID
    uint64_t start;
};
static struct coral_reply_slot coral_routes[8192];
static uint64_t coral_slow_peer[4096];
static struct coral_flow_total coral_totals[FLOW_COUNT];
static unsigned coral_flow_roles[4096];
static struct { uint64_t ids,deadline; unsigned op; } coral_locks[4096];

void coral_ulock_note(uint64_t tid,uint64_t owner,uint32_t opcode,uint64_t deadline)
{
    if (!tid || tid>UINT32_MAX || owner>UINT32_MAX) return;
    unsigned i=tid&4095;
    __atomic_store_n(&coral_locks[i].ids,0,__ATOMIC_RELAXED);
    __atomic_store_n(&coral_locks[i].deadline,deadline,__ATOMIC_RELAXED);
    __atomic_store_n(&coral_locks[i].op,opcode,__ATOMIC_RELAXED);
    __atomic_store_n(&coral_locks[i].ids,(tid<<32)|owner,__ATOMIC_RELEASE);
}

void coral_flow_attach(unsigned pid,unsigned role)
{
    if (pid && pid<=99999 && role<CORAL_WAITERS)
        __atomic_store_n(&coral_flow_roles[pid&4095],(pid<<8)|role,__ATOMIC_RELEASE);
}
void coral_flow_detach(unsigned pid)
{
    unsigned *p=&coral_flow_roles[pid&4095],v=__atomic_load_n(p,__ATOMIC_RELAXED);
    if ((v>>8)==pid) __atomic_compare_exchange_n(p,&v,0,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}
static inline unsigned coral_flow_role(unsigned pid)
{
    unsigned v=__atomic_load_n(&coral_flow_roles[pid&4095],__ATOMIC_ACQUIRE);
    return pid && (v>>8)==pid ? v&255 : CORAL_WAITERS;
}
static inline unsigned coral_flow_route(unsigned from,unsigned to)
{
    if (to==CORAL_LS || to==CORAL_LS_OTHER) {
        if (from==CORAL_MI) return FLOW_MI_LS;
        if (from==CORAL_IX) return FLOW_IX_LS;
    }
    if (from==CORAL_WRAPPER) {
        if (to==CORAL_MI) return FLOW_PL_MI;
        if (to==CORAL_IX) return FLOW_PL_IX;
        if (to==CORAL_SPLASH) return FLOW_PL_XB;
        if (to==CORAL_PASS) return FLOW_PL_PK;
        if (to==CORAL_SPRING) return FLOW_PL_SB;
    }
    if (from==CORAL_SPRING && to==CORAL_BKS) return FLOW_SB_BB;
    return FLOW_COUNT;
}
void coral_flow_read(struct coral_flow_total totals[FLOW_COUNT])
{
    for (unsigned i=0;i<FLOW_COUNT;i++) {
        totals[i].calls=__atomic_load_n(&coral_totals[i].calls,__ATOMIC_RELAXED);
        totals[i].timeouts=__atomic_load_n(&coral_totals[i].timeouts,__ATOMIC_RELAXED);
        totals[i].other=__atomic_load_n(&coral_totals[i].other,__ATOMIC_RELAXED);
        totals[i].max_ms=__atomic_load_n(&coral_totals[i].max_ms,__ATOMIC_RELAXED);
    }
}

// At a database replacement, look for recent open reply routes to this
// exact lsd. A concurrent request is evidence of overlap, not causation.
unsigned coral_flow_savers(unsigned pid)
{
    unsigned mask=0;
    uint64_t now=mach_absolute_time();
    for (unsigned i=0;i<8192;i++) {
        struct coral_reply_slot *slot=&coral_routes[i];
        uint64_t route=__atomic_load_n(&slot->route,__ATOMIC_ACQUIRE);
        if ((unsigned)route!=pid) continue;
        uint64_t start=__atomic_load_n(&slot->start,__ATOMIC_RELAXED);
        uint64_t caller=__atomic_load_n(&slot->caller,__ATOMIC_RELAXED);
        if ((caller>>32)!=(route>>32) || !start || start>now ||
            __atomic_load_n(&slot->route,__ATOMIC_ACQUIRE)!=route) continue;
        uint64_t ns=0;
        absolutetime_to_nanoseconds(now-start,&ns);
        if (ns>=60ULL*NSEC_PER_SEC) continue;
        unsigned who=coral_flow_role((unsigned)caller);
        if (who==CORAL_MI) mask|=1;
        if (who==CORAL_IX) mask|=2;
    }
    return mask;
}

void coral_reply_begin(ipc_port_t dest,uint32_t msg)
{
    uint64_t tid=thread_tid(current_thread());
    if (!tid || tid>UINT32_MAX) return;
    struct coral_reply_slot *slot=&coral_routes[tid&8191];
    // The caller already holds the destination lock.
    int peer=ipc_port_get_receiver_task_locked(dest,NULL);
    __atomic_store_n(&slot->route,0,__ATOMIC_RELAXED);
    if (peer<=0 || peer>99999) return;
    __atomic_store_n(&slot->caller,(tid<<32)|(unsigned)task_pid(current_task()),__ATOMIC_RELAXED);
    __atomic_store_n(&slot->start,mach_absolute_time(),__ATOMIC_RELAXED);
    __atomic_store_n(&slot->call,(tid<<32)|msg,__ATOMIC_RELAXED);
    __atomic_store_n(&slot->route,(tid<<32)|(unsigned)peer,__ATOMIC_RELEASE);
}

void coral_reply_end(thread_t self,mach_msg_return_t result)
{
    uint64_t tid=thread_tid(self);
    struct coral_reply_slot *slot=&coral_routes[tid&8191];
    uint64_t v=__atomic_load_n(&slot->route,__ATOMIC_ACQUIRE);
    if (!v || (v>>32)!=tid) return;
    uint64_t start=__atomic_load_n(&slot->start,__ATOMIC_RELAXED);
    if (!__atomic_compare_exchange_n(&slot->route,&v,0,false,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED)) return;
    uint64_t now=mach_absolute_time(),ns=0;
    if (!start || start>=now) return;
    absolutetime_to_nanoseconds(now-start,&ns);
    unsigned pid=(unsigned)task_pid(current_task());
    unsigned caller=coral_flow_role(pid);
    if (caller!=CORAL_WAITERS) {
        unsigned i=coral_flow_route(caller,coral_flow_role((unsigned)v));
        if (i<FLOW_COUNT) {
            struct coral_flow_total *t=&coral_totals[i];
            __atomic_fetch_add(&t->calls,1,__ATOMIC_RELAXED);
            if (result==MACH_RCV_TIMED_OUT) __atomic_fetch_add(&t->timeouts,1,__ATOMIC_RELAXED);
            else if (result!=MACH_MSG_SUCCESS) __atomic_fetch_add(&t->other,1,__ATOMIC_RELAXED);
            unsigned ms=(unsigned)MIN(ns/NSEC_PER_MSEC,UINT32_MAX);
            unsigned high=__atomic_load_n(&t->max_ms,__ATOMIC_RELAXED);
            for (unsigned j=0;j<3 && ms>high;j++)
                if (__atomic_compare_exchange_n(&t->max_ms,&high,ms,false,
                                                 __ATOMIC_RELAXED,__ATOMIC_RELAXED)) break;
        }
    }
    if (ns<250*NSEC_PER_MSEC) return;
    if (!pid || pid>=4096) return;
    // Last slow completed special-reply receive for this caller, its
    // receiver, elapsed tenths, and a saturating count. Includes timeouts.
    uint64_t *record=&coral_slow_peer[pid];
    uint64_t prior=__atomic_load_n(record,__ATOMIC_RELAXED);
    unsigned count=(unsigned)(prior>>40);
    unsigned tenth=(unsigned)MIN(ns/(100*NSEC_PER_MSEC),0x7fffffULL);
    for (unsigned retry=0;retry<3;retry++) {
        count=(unsigned)(prior>>40);
        uint64_t next=((uint64_t)(count==0xffffff ? count : count+1)<<40)|
            ((uint64_t)tenth<<17)|(v&0x1ffff);
        if (__atomic_compare_exchange_n(record,&prior,next,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED)) break;
    }
}

// The scheduler's runnable timer includes actual CPU time and time on
// the run queue. Take a consistent nonblocking read of just the main
// thread, using the lock order of XNU task_info. Never hold the spin
// lock across the per-CPU tally or wait for a busy processor.
static void coral_main_budget(task_t task,thread_t th,uint64_t tid,
                              struct coral_charge_view *charge)
{
    uint64_t ready=0,now=0;
    struct recount_times_mach times={0};
    bool valid=false;
    spl_t x=splsched();
    if (simple_lock_try(&th->sched_lock,&thread_lck_grp)) {
        now=mach_absolute_time();
        times=recount_thread_times(th);
        ready=timer_grab(&th->runnable_timer);
        uint64_t since=th->runnable_timer.tstamp;
        valid=!(th->state&TH_RUN) || (since && since<=now);
        if (valid && (th->state&TH_RUN)) ready+=now-since;
        thread_unlock(th);
    }
    splx(x);
    if (now) coral_charge_read(task->task_uniqueid,tid,now,ready,
                               times.rtm_user,times.rtm_system,valid,charge);
}

// Rank special replies ahead of ordinary receives, which include parked
// event loops. Scan every thread once, without stopping the task. Age is
// time since deschedule. It is not time inside a particular user method.
void coral_wait_detail(task_t t,uint64_t out[3],struct coral_focus *focus,unsigned main_tid,
                       struct coral_charge_view *charge)
{
    if (!t || !task_lock_try(t)) return;
    uint64_t now=mach_absolute_time(),longest=0,chosen=0,reply=0;
    unsigned rank=0,runnable=0,waiting=0;
    uint64_t lock_age=0;
    thread_t th;
    queue_iterate(&t->threads,th,thread_t,task_threads) {
        unsigned state=os_atomic_load(&th->state,relaxed);
        uint64_t tid=thread_tid(th);
        if (main_tid && main_tid==tid) {
            focus->main_seen=1;
            if (charge) coral_main_budget(t,th,tid,charge);
        }
        if (!(state&TH_WAIT)) { if (state&TH_RUN) ++runnable; continue; }
        ++waiting;
        unsigned hint=thread_get_block_hint(th);
        uint64_t last=os_atomic_load(&th->last_run_time,relaxed);
        uint64_t age=last && now>last ? now-last : 0;
        uint64_t value=0;
        if (hint==kThreadWaitPortReceive && th->ith_special_reply_port &&
            (void *)th->ith_object==(void *)th->ith_special_reply_port) {
            struct coral_reply_slot *slot=&coral_routes[tid&8191];
            uint64_t route=__atomic_load_n(&slot->route,__ATOMIC_ACQUIRE);
            uint64_t call=__atomic_load_n(&slot->call,__ATOMIC_RELAXED);
            if ((route>>32)==tid && (call>>32)==tid &&
                __atomic_load_n(&slot->route,__ATOMIC_ACQUIRE)==route)
                value=(route<<32)|(uint32_t)call;
        }
        unsigned code=coral_current_syscall(th);
        if (main_tid && main_tid==tid) {
            uint64_t ns=0;
            absolutetime_to_nanoseconds(age,&ns);
            focus->main_seen=2;
            focus->main_hint=hint;
            focus->main_peer=(unsigned)(value>>32);
            focus->main_code=code&65535;
            focus->main_age=(unsigned)(ns/NSEC_PER_SEC);
        }
        if (hint==kThreadWaitUserLock && age>lock_age) {
            unsigned i=tid&4095;
            uint64_t ids=__atomic_load_n(&coral_locks[i].ids,__ATOMIC_ACQUIRE);
            uint64_t deadline=__atomic_load_n(&coral_locks[i].deadline,__ATOMIC_RELAXED);
            unsigned op=__atomic_load_n(&coral_locks[i].op,__ATOMIC_RELAXED);
            if ((ids>>32)==tid && __atomic_load_n(&coral_locks[i].ids,__ATOMIC_ACQUIRE)==ids) {
                uint64_t ns=0;
                lock_age=age;
                absolutetime_to_nanoseconds(age,&ns);
                focus->lock_age=(unsigned)(ns/NSEC_PER_SEC);
                focus->lock_thread=(unsigned)tid;
                focus->owner=(unsigned)ids;
                focus->operation=op;
                focus->remaining=UINT32_MAX;
                if (deadline && deadline!=UINT64_MAX) {
                    absolutetime_to_nanoseconds(deadline>now ? deadline-now : 0,&ns);
                    focus->remaining=(unsigned)MIN(ns/NSEC_PER_SEC,UINT32_MAX-1);
                }
            }
        }
        unsigned weight=value ? 4 : hint==kThreadWaitParkedWorkQueue ||
            hint==kThreadWaitParkedBoundWorkQueue ? 1 :
            hint==kThreadWaitPortSetReceive || hint==kThreadWaitPortReceive ? 2 : 3;
        if (weight<rank || (weight==rank && age<=longest)) continue;
        rank=weight; longest=age; reply=value;
        chosen=(uint64_t)(code&0xffff)<<8 | (hint&255);
    }
    unsigned pid=(unsigned)task_pid(t);
    task_unlock(t);
    uint64_t ns=0;
    absolutetime_to_nanoseconds(longest,&ns);
    out[0]=(MIN(ns/NSEC_PER_SEC,0x7fffffULL)<<40) | ((uint64_t)MIN(runnable,255u)<<32) |
           ((uint64_t)MIN(waiting,255u)<<24) | chosen | (1ULL<<63);
    out[1]=reply;
    out[2]=pid<4096 ? __atomic_load_n(&coral_slow_peer[pid],__ATOMIC_ACQUIRE) : 0;
}
