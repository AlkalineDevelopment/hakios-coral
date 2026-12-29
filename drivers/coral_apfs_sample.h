// SPDX-License-Identifier: APSL-2.0
// Observe Data VFS results without altering them or exporting file names.
#pragma once
#include <sys/proc.h>
extern void coral_store_event(unsigned op,int error,unsigned long long bytes,bool db);
static inline bool coral_store_name(struct componentname *name)
{
    const char *suffix=".csstore";
    return name && name->cn_namelen>8 &&
        !memcmp(name->cn_nameptr+name->cn_namelen-8,suffix,8);
}
// The namespace observer distinguishes the first successful read-open of
// an existing store from a newly created file. Keep all return codes intact.
static int coral_store_open(struct vnop_open_args *ap)
{
    int rc=apfs_rw_open(ap);
    if (!rc && (ap->a_mode&FREAD) && vnode_isreg(ap->a_vp)) {
        proc_t p=current_proc();
        if (!p) return rc;
        const char *process=proc_best_name(p);
        if (strcmp(process,"lsd") && strcmp(process,"com.apple.lsd") &&
            strcmp(process,"com.apple.lsd.system")) return rc;
        const char *name=vnode_getname(ap->a_vp);
        if (name) {
            size_t n=strlen(name);
            if (n>8 && !memcmp(name+n-8,".csstore",8))
                coral_store_event(4,0,0,true);
            vnode_putname(name);
        }
    }
    return rc;
}
static int coral_store_lookup(struct vnop_lookup_args *ap)
{
    bool store=coral_store_name(ap->a_cnp);
    int rc=apfs_rw_lookup(ap);
    if (store && rc==ENOENT) coral_store_event(5,0,0,true);
    return rc;
}
static int coral_store_remove(struct vnop_remove_args *ap)
{
    bool store=coral_store_name(ap->a_cnp);
    int rc=apfs_rw_remove(ap);
    if (store && !rc) coral_store_event(6,0,0,true);
    return rc;
}
static int coral_store_create(struct vnop_create_args *ap)
{
    int rc=apfs_rw_create(ap);
    if (coral_store_name(ap->a_cnp)) coral_store_event(1,rc,0,true);
    return rc;
}
static int coral_store_rename(struct vnop_rename_args *ap)
{
    bool target=coral_store_name(ap->a_tcnp);
    int rc=apfs_rw_rename(ap);
    if (target || rc) coral_store_event(2,rc,0,target);
    return rc;
}
static int coral_store_renamex(struct vnop_renamex_args *ap)
{
    bool target=coral_store_name(ap->a_tcnp) ||
        ((ap->a_flags&VFS_RENAME_SWAP) && coral_store_name(ap->a_fcnp));
    int rc=apfs_rw_renamex(ap);
    if (target || rc) coral_store_event(2,rc,0,target);
    return rc;
}
static int coral_store_write(struct vnop_write_args *ap)
{
    user_ssize_t before=uio_resid(ap->a_uio);
    int rc=apfs_rw_write(ap);
    user_ssize_t after=uio_resid(ap->a_uio);
    coral_store_event(3,rc,before>after ? (uint64_t)(before-after) : 0,false);
    return rc;
}
