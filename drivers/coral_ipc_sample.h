// SPDX-License-Identifier: APSL-2.0
// Compiled inside Mach's task.c. Sample user special-reply IPC only.
// All values are scalar observations. Never keep a port, kmsg or task.
#pragma once
#include <ipc/ipc_port.h>
#include <kern/block_hint.h>

void coral_reply_begin(ipc_port_t dest,uint32_t msg);
void coral_reply_end(thread_t self);
void coral_wait_detail(task_t t,uint64_t out[3]);
extern unsigned coral_current_syscall(thread_t thread);

// A thread ID remains unique. Hash collisions can lose a measurement,
// never wait for a lock on the Mach message path.
struct coral_reply_slot {
    uint64_t route; // thread, receiver
    uint64_t call;  // thread, message ID
    uint64_t start;
};
static struct coral_reply_slot coral_routes[8192];
static uint64_t coral_slow_peer[4096];

void coral_reply_begin(ipc_port_t dest,uint32_t msg)
{
    uint64_t tid=thread_tid(current_thread());
    if (!tid || tid>UINT32_MAX) return;
    struct coral_reply_slot *slot=&coral_routes[tid&8191];
    // The caller already holds the destination lock.
    int peer=ipc_port_get_receiver_task_locked(dest,NULL);
    __atomic_store_n(&slot->route,0,__ATOMIC_RELAXED);
    if (peer<=0 || peer>99999) return;
    __atomic_store_n(&slot->start,mach_absolute_time(),__ATOMIC_RELAXED);
    __atomic_store_n(&slot->call,(tid<<32)|msg,__ATOMIC_RELAXED);
    __atomic_store_n(&slot->route,(tid<<32)|(unsigned)peer,__ATOMIC_RELEASE);
}

void coral_reply_end(thread_t self)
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
    if (ns<250*NSEC_PER_MSEC) return;
    unsigned pid=(unsigned)task_pid(current_task());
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

// Rank special replies ahead of ordinary receives, which include parked
// event loops. Scan every thread once, without stopping the task. Age is
// time since deschedule. It is not time inside a particular user method.
void coral_wait_detail(task_t t,uint64_t out[3])
{
    if (!t || !task_lock_try(t)) return;
    uint64_t now=mach_absolute_time(),longest=0,chosen=0,reply=0;
    unsigned rank=0,runnable=0,waiting=0;
    thread_t th;
    queue_iterate(&t->threads,th,thread_t,task_threads) {
        unsigned state=os_atomic_load(&th->state,relaxed);
        if (!(state&TH_WAIT)) { if (state&TH_RUN) ++runnable; continue; }
        ++waiting;
        unsigned hint=thread_get_block_hint(th);
        uint64_t last=os_atomic_load(&th->last_run_time,relaxed);
        uint64_t age=last && now>last ? now-last : 0;
        uint64_t value=0;
        if (hint==kThreadWaitPortReceive && th->ith_special_reply_port &&
            (void *)th->ith_object==(void *)th->ith_special_reply_port) {
            uint64_t tid=thread_tid(th);
            struct coral_reply_slot *slot=&coral_routes[tid&8191];
            uint64_t route=__atomic_load_n(&slot->route,__ATOMIC_ACQUIRE);
            uint64_t call=__atomic_load_n(&slot->call,__ATOMIC_RELAXED);
            if ((route>>32)==tid && (call>>32)==tid &&
                __atomic_load_n(&slot->route,__ATOMIC_ACQUIRE)==route)
                value=(route<<32)|(uint32_t)call;
        }
        unsigned code=coral_current_syscall(th);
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
