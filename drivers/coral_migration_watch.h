// SPDX-License-Identifier: APSL-2.0
// The physical trace stores aggregate service and bundle observations.
// Keep raw paths, port names, wait events and kernel addresses off screen.
#pragma once
#include <sys/vnode.h>
#include <sys/mount.h>
#include <kern/block_hint.h>
#include <kern/recount.h>
static const struct coral_manifest_directory coral_manifests[]={
#include "coral_manifest_ids.h"
};
enum { CORAL_MANIFEST_COUNT=sizeof(coral_manifests)/sizeof(coral_manifests[0]) };
_Static_assert(CORAL_MANIFEST_COUNT>0 && CORAL_MANIFEST_COUNT<=4096,"manifest inventory");
static uint32_t coral_open_bits[(CORAL_MANIFEST_COUNT+31)/32];
static unsigned coral_manifest_total,coral_distinct[3];

// Resolve only known System bundle directory IDs. An inode on a Cryptex
// can have the same number, and PID 1 reads all 50 staged aliases itself.
static void coral_manifest_open(vnode_t vp,uint64_t directory)
{
    unsigned i=coral_manifest_index(coral_manifests,CORAL_MANIFEST_COUNT,directory);
    if (i==CORAL_MANIFEST_COUNT || !(vfs_flags(vnode_mount(vp))&MNT_ROOTFS)) return;
    const char *name=vnode_getname(vp);
    if (!name) return;
    bool match=!strcmp(name,"Info.plist");
    vnode_putname(name);
    if (!match) return;
    __atomic_fetch_add(&coral_manifest_total,1,__ATOMIC_RELAXED);
    if (coral_manifests[i].extension<3 && coral_manifest_first(coral_open_bits,i))
        __atomic_fetch_add(&coral_distinct[coral_manifests[i].extension],1,__ATOMIC_RELAXED);
}
static const struct {
    uint64_t directory;
    const char *executable,*label;
} coral_plugins[]={
#include "coral_migration_ids.h"
};
_Static_assert(sizeof(coral_plugins)/sizeof(coral_plugins[0])==57,"24B156 migration inventory");
static uint64_t coral_opened[64];
static unsigned coral_bundles_seen;
void coral_bundle_open(vnode_t vp,uint64_t directory);
void coral_bundle_open(vnode_t vp,uint64_t directory)
{
    if (!coral_bar_log || !directory) return;
    proc_t p=current_proc();
    if (!p) return;
    const char *process=proc_best_name(p);
    if (!coral_plugin_task(process)) {
        unsigned role=coral_server_role(process);
        if (role==CORAL_LS || role==CORAL_MI) coral_manifest_open(vp,directory);
        return;
    }
    uint64_t uid=proc_uniqueid(p);
    if (!uid || uid>(UINT64_MAX>>8)) return;
    for (unsigned i=0;i<57;i++) {
        if (coral_plugins[i].directory!=directory) continue;
        const char *name=vnode_getname(vp);
        if (!name) return;
        bool match=!strcmp(name,coral_plugins[i].executable) || !strcmp(name,"Info.plist");
        vnode_putname(name);
        if (match) {
            __atomic_store_n(&coral_opened[uid&63],(uid<<8)|(i+1),__ATOMIC_RELEASE);
            // The same wrapper can open both bundles while tasks overlap.
            unsigned bit=!strcmp(coral_plugins[i].executable,"PassbookDataMigrator") ? 1 :
                !strcmp(coral_plugins[i].executable,"SpringBoard") ? 2 : 0;
            if (bit) __atomic_fetch_or(&coral_bundles_seen,bit,__ATOMIC_RELAXED);
        }
        break;
    }
}
static const char *coral_current_plugin(uint64_t uid)
{
    uint64_t item=__atomic_load_n(&coral_opened[uid&63],__ATOMIC_ACQUIRE);
    unsigned id=item&255;
    return uid && uid==(item>>8) && id && id<=57 ? coral_plugins[id-1].label : NULL;
}

extern unsigned coral_wait_hint(task_t);
extern bool coral_idle_ticks(unsigned logical,uint64_t *ticks);

// Only the existing two-second diagnostic worker touches these frames.
// The proc reference stays with proc_iterate. Keep no task or thread pointers.
static struct coral_server_frame coral_previous,coral_current;

#ifdef CORAL_DATA
#include <sys/user.h>
extern struct coral_data_report coral_data_snapshot(void);
extern uint64_t coral_cluster_writes(void);
static unsigned coral_launch_sample_pid,coral_launch_age;
static struct coral_focus coral_focus_now[CORAL_WAITERS],coral_install_wait;
static struct coral_charge_view coral_sb_budget;
static unsigned coral_install_role,coral_install_tick;
static unsigned coral_ls_reads,coral_ls_early,coral_ls_absent,coral_ls_removed;
static unsigned coral_ls_mi,coral_ls_ix;

// Only the existing observer writes this ledger. A gap, a reused PID or a
// slot collision discards one interval. Keep numeric IDs and rates alone.
static struct {
    uint64_t uid,at,all,user;
    unsigned tick;
} coral_cost[2048];
static unsigned coral_tick;
static struct coral_server_rate coral_top,coral_sb_cost;
static void coral_activity_begin(void)
{
    ++coral_tick;
    memset(&coral_top,0,sizeof(coral_top));
    memset(&coral_sb_cost,0,sizeof(coral_sb_cost));
    memset(&coral_sb_budget,0,sizeof(coral_sb_budget));
    memset(coral_focus_now,0,sizeof(coral_focus_now));
    lck_mtx_lock(&coral_view_lock);
    coral_launch_copy=coral_launch_live;
    coral_launch_sample_pid=coral_launch_pid;
    uint64_t published=coral_launch_at;
    lck_mtx_unlock(&coral_view_lock);
    uint64_t ns=0,now=mach_absolute_time();
    if (published && now>published) absolutetime_to_nanoseconds(now-published,&ns);
    coral_launch_age=(unsigned)(ns/NSEC_PER_SEC);
    if (coral_launch_copy.flags&CORAL_LAUNCH_ACTIVE)
        __atomic_store_n(&coral_charge_target,0,__ATOMIC_RELEASE);
}
static void coral_activity_cost(const struct coral_server_time *n,const char *name)
{
    if (!n->pid || !n->uid) return;
    unsigned i=n->pid&2047;
    if (coral_cost[i].uid==n->uid && coral_cost[i].tick+1==coral_tick &&
        n->at>coral_cost[i].at && n->all>=coral_cost[i].all && n->user>=coral_cost[i].user) {
        uint64_t dt=n->at-coral_cost[i].at,all=n->all-coral_cost[i].all,user=n->user-coral_cost[i].user;
        if (dt<UINT64_MAX/1000 && all<=8*dt && user<=all) {
            struct coral_server_rate rate={.valid=true,.pid=n->pid,
                .cpu=coral_core_pct(all,dt),.user=coral_core_pct(user,dt)};
            if (rate.cpu>coral_top.cpu) coral_top=rate;
            if (!strcmp(name,"SpringBoard")) coral_sb_cost=rate;
        }
    }
    coral_cost[i].uid=n->uid; coral_cost[i].at=n->at; coral_cost[i].tick=coral_tick;
    coral_cost[i].all=n->all; coral_cost[i].user=n->user;
}
unsigned coral_current_syscall(thread_t thread);
unsigned coral_current_syscall(thread_t thread)
{
    struct uthread *u=get_bsdthread_info(thread);
    return u ? __atomic_load_n(&u->syscall_code,__ATOMIC_RELAXED) : 0;
}

static unsigned coral_ls_created,coral_ls_renamed,coral_ls_errno,coral_ls_errors;
static uint64_t coral_ls_written,coral_all_written;
void coral_store_event(unsigned op,int error,unsigned long long bytes,bool db);
void coral_store_event(unsigned op,int error,unsigned long long bytes,bool db)
{
    if (!coral_bar_log) return;
    if (bytes) __atomic_fetch_add(&coral_all_written,bytes,__ATOMIC_RELAXED);
    proc_t p=current_proc();
    if (!p || coral_server_role(proc_best_name(p))!=CORAL_LS) return;
    if (error) {
        __atomic_store_n(&coral_ls_errno,(op<<16)|(error&65535),__ATOMIC_RELAXED);
        __atomic_fetch_add(&coral_ls_errors,1,__ATOMIC_RELAXED);
    }
    if (bytes) __atomic_fetch_add(&coral_ls_written,bytes,__ATOMIC_RELAXED);
    if (db && !error) {
        if (op==1) __atomic_fetch_add(&coral_ls_created,1,__ATOMIC_RELAXED);
        if (op==2) {
            __atomic_fetch_add(&coral_ls_renamed,1,__ATOMIC_RELAXED);
            unsigned mask=coral_flow_savers((unsigned)proc_pid(p));
            if (mask&1) __atomic_fetch_add(&coral_ls_mi,1,__ATOMIC_RELAXED);
            if (mask&2) __atomic_fetch_add(&coral_ls_ix,1,__ATOMIC_RELAXED);
        }
        if (op==4) {
            __atomic_fetch_add(&coral_ls_reads,1,__ATOMIC_RELAXED);
            if (!__atomic_load_n(&coral_ls_created,__ATOMIC_RELAXED) &&
                !__atomic_load_n(&coral_ls_renamed,__ATOMIC_RELAXED))
                __atomic_fetch_add(&coral_ls_early,1,__ATOMIC_RELAXED);
        }
        if (op==5) __atomic_fetch_add(&coral_ls_absent,1,__ATOMIC_RELAXED);
        if (op==6) __atomic_fetch_add(&coral_ls_removed,1,__ATOMIC_RELAXED);
    }
}
static void coral_observe_wait(unsigned role,task_t task)
{
    uint64_t *sample=coral_current.wait[role];
    memset(sample,0,sizeof(coral_current.wait[role]));
    struct coral_focus *f=&coral_focus_now[role];
    unsigned pid=(unsigned)task_pid(task);
    coral_flow_attach(pid,role);
    memset(f,0,sizeof(*f));
    coral_wait_detail(task,sample,f,role==CORAL_SPRING && pid==coral_launch_sample_pid ?
                      coral_launch_copy.main_tid : 0,
                      (coral_launch_copy.flags&CORAL_LAUNCH_ACTIVE) ? NULL : &coral_sb_budget);
    if ((role==CORAL_WRAPPER || role==CORAL_MI || role==CORAL_IX) &&
        f->lock_thread && (!coral_install_wait.lock_thread || f->lock_age>coral_install_wait.lock_age)) {
        coral_install_wait=*f;
        coral_install_role=role;
        coral_install_tick=coral_tick;
    }
}
static void coral_peer_label(unsigned pid,char out[7])
{
    char name[32]={0};
    if (pid && pid<100000) proc_name((int)pid,name,sizeof(name));
    unsigned n=0;
    for (unsigned i=0;i<sizeof(name) && name[i] && n<6;i++) {
        char c=name[i];
        if (c>='a' && c<='z') c-='a'-'A';
        if ((c>='A' && c<='Z') || (c>='0' && c<='9')) out[n++]=c;
    }
    out[n]=0;
}
#endif

static void coral_server_observe(proc_t p,const char *name)
{
    unsigned role=coral_server_role(name);
#ifndef CORAL_DATA
    if (role==CORAL_SERVERS) return;
#endif
    task_t t=proc_task(p);
    if (!t) return;
    struct recount_usage all={0},perf={0};
    recount_task_usage_cpu_kinds(t,&all,&perf,NULL);
    struct recount_times_mach a=recount_usage_times_mach(&all),b=recount_usage_times_mach(&perf);
    struct coral_server_time measured={
        .pid=(unsigned)proc_pid(p),.uid=proc_uniqueid(p),.at=mach_absolute_time(),
        .all=a.rtm_user+a.rtm_system,.perf=b.rtm_user+b.rtm_system,.user=a.rtm_user};
#ifdef CORAL_DATA
    coral_activity_cost(&measured,name);
    if (role==CORAL_SERVERS) return;
    unsigned prior=coral_current.task[CORAL_LS].pid;
#endif
    coral_server_add(&coral_current,role,measured);
#ifdef CORAL_DATA
    if (role==CORAL_LS && prior && prior==coral_current.task[CORAL_LS_OTHER].pid)
        memcpy(coral_current.wait[CORAL_LS_OTHER],coral_current.wait[CORAL_LS],sizeof(coral_current.wait[0]));
    if (role==CORAL_LS && coral_current.task[role].pid!=(unsigned)proc_pid(p)) role=CORAL_LS_OTHER;
    if (coral_current.task[role].pid==(unsigned)proc_pid(p)) coral_observe_wait(role,t);
#endif
}

static struct coral_server_report coral_server_finish(void)
{
    bool ready=true;
    for (unsigned i=0;i<8;i++)
        if (!coral_idle_ticks(i,&coral_current.idle[i])) ready=false;
    coral_current.at=ready ? mach_absolute_time() : 0;
    struct coral_server_report r=coral_server_rates(&coral_previous,&coral_current);
#ifdef CORAL_DATA
    memcpy(r.wait,coral_current.wait,sizeof(r.wait));
    for (unsigned i=0;i<CORAL_WAITERS;i++) {
        unsigned peer=(unsigned)(r.wait[i][1]>>32);
        if (peer) coral_peer_label(peer,r.peer[i]);
    }
    r.cluster_mib=(unsigned)(coral_cluster_writes()>>20);
    r.volume=coral_data_snapshot();
    r.logical_mib=(unsigned)(__atomic_load_n(&coral_all_written,__ATOMIC_RELAXED)>>20);
    r.creates=__atomic_load_n(&coral_ls_created,__ATOMIC_RELAXED);
    r.renames=__atomic_load_n(&coral_ls_renamed,__ATOMIC_RELAXED);
    r.last_error=__atomic_load_n(&coral_ls_errno,__ATOMIC_RELAXED);
    r.save_errors=__atomic_load_n(&coral_ls_errors,__ATOMIC_RELAXED);
    r.ls_kib=(unsigned)(__atomic_load_n(&coral_ls_written,__ATOMIC_RELAXED)>>10);
#endif
    coral_previous=coral_current;
    coral_current=(struct coral_server_frame){0};
    r.apps=__atomic_load_n(&coral_distinct[0],__ATOMIC_RELAXED);
    r.extensions=__atomic_load_n(&coral_distinct[1],__ATOMIC_RELAXED);
    r.opens=__atomic_load_n(&coral_manifest_total,__ATOMIC_RELAXED);
    r.ls_exits=__atomic_load_n(&coral_ls_exits,__ATOMIC_RELAXED);
    r.mi_exits=__atomic_load_n(&coral_mi_exits,__ATOMIC_RELAXED);
    return r;
}
extern uint64_t coral_mount_ticks,coral_writer_ticks;
static unsigned coral_acquisition_ms(uint64_t *counter)
{
    uint64_t ns=0;
    absolutetime_to_nanoseconds(__atomic_load_n(counter,__ATOMIC_RELAXED),&ns);
    return (unsigned)(ns/NSEC_PER_MSEC);
}
