// SPDX-License-Identifier: MIT
// Native startup sampler. A percent is a fraction of one core. An interval
// is valid only across consecutive observations of the same process.
#pragma once
#include "coral_data_report.h"

enum { CORAL_LS, CORAL_LS_OTHER, CORAL_MI, CORAL_CM, CORAL_IX,
       CORAL_SPLASH, CORAL_PASS, CORAL_BKS, CORAL_SERVERS };
enum { CORAL_WRAPPER=CORAL_SERVERS, CORAL_MIGRATOR, CORAL_SPRING, CORAL_THERMAL, CORAL_WAITERS };
struct coral_server_time {
    uint64_t uid,at,all,perf,user;
    unsigned pid;
};

struct coral_server_frame {
    struct coral_server_time task[CORAL_SERVERS];
    uint64_t at,idle[8];
    uint64_t wait[CORAL_WAITERS][3];
    bool extra;
};

struct coral_server_rate {
    unsigned pid,cpu,perf,user;
    bool valid;
};

struct coral_server_report {
    struct coral_server_rate task[CORAL_SERVERS];
    unsigned apps,extensions,opens,ls_exits,mi_exits;
    struct coral_data_report volume;
    unsigned logical_mib,cluster_mib;
    uint64_t wait[CORAL_WAITERS][3];
    char peer[CORAL_WAITERS][7];
    unsigned creates,renames,ls_kib,last_error,save_errors;
    unsigned busy[2];
    bool enabled,extra,idle_valid;
};

static inline unsigned coral_server_role(const char *name)
{
    if (!name) return CORAL_SERVERS;
    if (!strcmp(name,"lsd") || !strcmp(name,"com.apple.lsd") ||
        !strcmp(name,"com.apple.lsd.system")) return CORAL_LS;
    if (!strcmp(name,"installd") || !strcmp(name,"com.apple.mobile.installd")) return CORAL_MI;
    if (!strcmp(name,"containermanagerd") || !strcmp(name,"com.apple.containermanagerd"))
        return CORAL_CM;
    if (!strcmp(name,"installcoordinationd")) return CORAL_IX;
    if (!strcmp(name,"splashboardd")) return CORAL_SPLASH;
    if (!strcmp(name,"passd")) return CORAL_PASS;
    if (!strcmp(name,"backboardd")) return CORAL_BKS;
    return CORAL_SERVERS;
}

// Keep the two oldest lsd processes, independently of enumeration order.
// Their order says nothing about which bootstrap domain each serves.
static inline void coral_server_add(struct coral_server_frame *f,unsigned role,
                                    struct coral_server_time t)
{
    if (!t.uid || !t.pid || t.pid>99999 || role>=CORAL_SERVERS) return;
    unsigned end=role==CORAL_LS ? CORAL_LS_OTHER : role;
    for (unsigned i=role;i<=end;i++) {
        struct coral_server_time old=f->task[i];
        if (old.uid==t.uid) return;
        if (!old.uid || old.uid>t.uid) {
            f->task[i]=t;
            if (!old.uid) return;
            t=old;
        }
    }
    f->extra=true;
}

static inline unsigned coral_core_pct(uint64_t used,uint64_t elapsed)
{
    // Callers bound used to eight core intervals and elapsed below UINT64_MAX/1000.
    return (unsigned)((100*used+elapsed/2)/elapsed);
}

static inline struct coral_server_report coral_server_rates(
    const struct coral_server_frame *before,const struct coral_server_frame *now)
{
    struct coral_server_report r={.enabled=true,.extra=now->extra};
    for (unsigned i=0;i<CORAL_SERVERS;i++) {
        const struct coral_server_time *n=&now->task[i];
        struct coral_server_rate *v=&r.task[i];
        v->pid=n->pid;
        if (!n->uid) continue;
        for (unsigned j=0;j<CORAL_SERVERS;j++) {
            const struct coral_server_time *b=&before->task[j];
            if (b->uid!=n->uid || b->pid!=n->pid || !b->at || n->at<=b->at ||
                b->perf>n->perf || b->all>n->all) continue;
            uint64_t elapsed=n->at-b->at,all=n->all-b->all,perf=n->perf-b->perf;
            if (elapsed>UINT64_MAX/1000 || perf>all || all>elapsed*8) break;
            v->cpu=coral_core_pct(all,elapsed);
            v->perf=coral_core_pct(perf,elapsed);
            if (n->user>=b->user && n->user-b->user<=all)
                v->user=coral_core_pct(n->user-b->user,elapsed);
            v->valid=true;
            break;
        }
    }
    // The native prime mapping uses logical 0..3 for the four P cores.
    if (!before->at || now->at<=before->at) return r;
    uint64_t elapsed=now->at-before->at,busy[2]={0};
    if (elapsed>UINT64_MAX/1000) return r;
    for (unsigned i=0;i<8;i++) {
        if (now->idle[i]<before->idle[i]) return r;
        uint64_t idle=now->idle[i]-before->idle[i];
        // Idle ticks are read sequentially. Tolerate a small sampling skew.
        if (idle>elapsed+elapsed/100) return r;
        if (idle<elapsed) busy[i/4]+=elapsed-idle;
    }
    for (unsigned i=0;i<2;i++) r.busy[i]=coral_core_pct(busy[i],elapsed);
    r.idle_valid=true;
    return r;
}

struct coral_manifest_directory { uint64_t id; unsigned extension; };
static inline unsigned coral_manifest_index(const struct coral_manifest_directory *a,
                                             unsigned count,uint64_t id)
{
    unsigned lo=0,hi=count;
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2;
        if (a[mid].id<id) lo=mid+1;
        else hi=mid;
    }
    return lo<count && a[lo].id==id ? lo : count;
}

// One bit per System-volume bundle. Concurrent opens and service restarts
// cannot inflate unique counts. An open does not imply registration.
static inline bool coral_manifest_first(uint32_t *words,unsigned index)
{
    uint32_t bit=1u<<(index%32);
    return !(__atomic_fetch_or(&words[index/32],bit,__ATOMIC_RELAXED)&bit);
}
