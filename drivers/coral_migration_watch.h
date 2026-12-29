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
static unsigned coral_manifest_total,coral_distinct[2];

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
    if (coral_manifest_first(coral_open_bits,i))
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
        if (match) __atomic_store_n(&coral_opened[uid&63],(uid<<8)|(i+1),__ATOMIC_RELEASE);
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
extern void coral_wait_detail(task_t,uint64_t [3]);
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
        if (op==2) __atomic_fetch_add(&coral_ls_renamed,1,__ATOMIC_RELAXED);
    }
}
static void coral_observe_wait(unsigned role,task_t task)
{
    uint64_t *sample=coral_current.wait[role];
    memset(sample,0,sizeof(coral_current.wait[role]));
    coral_wait_detail(task,sample);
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
    if (role==CORAL_SERVERS) return;
    task_t t=proc_task(p);
    if (!t) return;
    struct recount_usage all={0},perf={0};
    recount_task_usage_cpu_kinds(t,&all,&perf,NULL);
    struct recount_times_mach a=recount_usage_times_mach(&all),b=recount_usage_times_mach(&perf);
#ifdef CORAL_DATA
    unsigned prior=coral_current.task[CORAL_LS].pid;
#endif
    coral_server_add(&coral_current,role,(struct coral_server_time){
        .pid=(unsigned)proc_pid(p),.uid=proc_uniqueid(p),.at=mach_absolute_time(),
        .all=a.rtm_user+a.rtm_system,.perf=b.rtm_user+b.rtm_system});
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
