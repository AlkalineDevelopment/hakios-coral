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
