// SPDX-License-Identifier: APSL-2.0
// The physical trace stores only a 24B156 bundle ordinal and wait class.
// Keep raw paths, port names, wait events and kernel addresses off screen.
#pragma once
#include <sys/vnode.h>
#include <kern/block_hint.h>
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
    if (!p || !coral_plugin_task(proc_best_name(p))) return;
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
extern uint64_t coral_mount_ticks,coral_writer_ticks;
static unsigned coral_acquisition_ms(uint64_t *counter)
{
    uint64_t ns=0;
    absolutetime_to_nanoseconds(__atomic_load_n(counter,__ATOMIC_RELAXED),&ns);
    return (unsigned)(ns/NSEC_PER_MSEC);
}
