// SPDX-License-Identifier: MIT
// Included once from XNU recount.c, only on the physical Data trace.
#pragma once
#include "coral_charge.h"

// One writer per CPU with interrupts masked. A separate line for each
// writer avoids a global atomic increment on every exception. Storage
// belongs to one launch forever, even after another launch takes over.
struct coral_charge_bank {
    struct coral_charge process,main;
} __attribute__((aligned(128)));
struct coral_charge_run {
    uint64_t uid,tid,start,ready,user,system,sampled,last;
    unsigned interval;
    struct coral_charge_bank cpu[CORAL_CHARGE_CPUS];
};
static struct coral_charge_run coral_charge_runs[CORAL_CHARGE_RUNS];
static unsigned coral_charge_slots;
uint64_t coral_charge_target __attribute__((aligned(128)));
uint64_t coral_cause_tags[CORAL_CHARGE_TAGS] __attribute__((aligned(128)));

static inline void coral_charge_add(uint64_t *slot,uint64_t ticks)
{
    __atomic_store_n(slot,__atomic_load_n(slot,__ATOMIC_RELAXED)+ticks,__ATOMIC_RELAXED);
}

static inline void coral_charge_piece(struct coral_charge *dest,unsigned kind,
                                     uint64_t ticks,bool returning)
{
    if (kind==CORAL_KINDS) {
        coral_charge_add(&dest->user,ticks);
    } else {
        coral_charge_add(&dest->kernel[kind],ticks);
        if (returning && kind==CORAL_EMU_K) coral_charge_add(&dest->handled,1);
    }
}

// Called at the original accounting boundaries, including deschedule.
// Do not read a clock, acquire a lock, or perform any allocation here.
// Keep the thread and task field reads behind the gate. Passing the
// fields as normal arguments loads them even on an unmeasured interval.
#define coral_account(uid,tid,cpu,ticks,user,returning) do {                   \
    uint64_t selected=__atomic_load_n(&coral_charge_target,__ATOMIC_ACQUIRE); \
    if (__builtin_expect(selected!=0,0) && (selected>>16)==(uid))             \
        coral_charge_ticks(selected,(tid),(cpu),(ticks),(user),(returning));   \
} while (0)

static inline void coral_charge_ticks(uint64_t key,uint64_t tid,unsigned cpu,
                                      uint64_t ticks,bool user,bool returning)
{
    if (cpu>=CORAL_CHARGE_CPUS || !tid || tid>UINT32_MAX) return;
    struct coral_charge_run *p=&coral_charge_runs[key&7];
    struct coral_charge_bank *bank=&p->cpu[cpu];
    uint64_t *tag=&coral_cause_tags[tid&(CORAL_CHARGE_TAGS-1)];
    uint64_t base=coral_charge_tag(tid,key);
    unsigned kind;
    if (user) {
        __atomic_store_n(tag,base,__ATOMIC_RELAXED);
        kind=CORAL_KINDS;
    } else {
        uint64_t v=__atomic_load_n(tag,__ATOMIC_RELAXED);
        kind=(v&~3ULL)==base ? (unsigned)(v&3) : CORAL_OTHER_K;
    }
    coral_charge_piece(&bank->process,kind,ticks,returning);
    if (tid==p->tid) coral_charge_piece(&bank->main,kind,ticks,returning);
}

static void coral_charge_sum(struct coral_charge *out,const struct coral_charge *in)
{
    for (unsigned i=0;i<CORAL_KINDS;i++)
        out->kernel[i]+=__atomic_load_n(&in->kernel[i],__ATOMIC_RELAXED);
    out->user+=__atomic_load_n(&in->user,__ATOMIC_RELAXED);
    out->handled+=__atomic_load_n(&in->handled,__ATOMIC_RELAXED);
}

// Single reader, the existing two-second process scan. Use the kernel's
// immutable task identity plus a confirmed member TID. Never merge PIDs.
void coral_charge_read(uint64_t uid,uint64_t tid,uint64_t now,uint64_t ready,
                       uint64_t user,uint64_t system,bool valid,struct coral_charge_view *out)
{
    *out=(struct coral_charge_view){0};
    if (!uid || uid>(UINT64_MAX>>16) || !tid || tid>UINT32_MAX) return;
    struct coral_charge_run *p=coral_charge_slots ? &coral_charge_runs[coral_charge_slots-1] : NULL;
    if (!p || uid!=p->uid) {
        __atomic_store_n(&coral_charge_target,0,__ATOMIC_RELEASE);
        if (coral_charge_slots==CORAL_CHARGE_RUNS || !valid) return;
        unsigned i=coral_charge_slots++;
        p=&coral_charge_runs[i];
        p->uid=uid;
        p->tid=tid;
        p->start=now;
        p->last=now;
        p->ready=ready;
        p->user=user;
        p->system=system;
        __atomic_store_n(&coral_charge_target,(uid<<16)|i,__ATOMIC_RELEASE);
        return;
    }
    if (p->tid!=tid || now<=p->last) return;
    // Classify one in four intervals. Independent XNU thread accounting
    // covers the other three. Change the tag on every window so a long
    // wait that straddles windows cannot inherit its old cause.
    if (__atomic_load_n(&coral_charge_target,__ATOMIC_RELAXED)) {
        __atomic_store_n(&coral_charge_target,0,__ATOMIC_RELEASE);
        p->sampled+=now-p->last;
    }
    p->last=now;
    if (++p->interval%4==0 && p->interval/4<8192) {
        uint64_t key=(uid<<16)|((p->interval/4)<<3)|(coral_charge_slots-1);
        __atomic_store_n(&coral_charge_target,key,__ATOMIC_RELEASE);
    }
    if (user<p->user || system<p->system) return;
    out->elapsed=now-p->start;
    out->sampled=p->sampled;
    out->user=user-p->user;
    out->system=system-p->system;
    out->have_ready=valid && ready>=p->ready;
    if (out->have_ready) out->ready=ready-p->ready;
    for (unsigned i=0;i<CORAL_CHARGE_CPUS;i++) {
        coral_charge_sum(&out->process,&p->cpu[i].process);
        coral_charge_sum(&out->main,&p->cpu[i].main);
    }
}
