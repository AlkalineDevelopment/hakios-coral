// SPDX-License-Identifier: MIT
// Test stand-in for HakiOS's APFS reader. mkapfs lays every file out in one
// piece. This lists files and fragments from a text file named by
// CORAL_TEST_EXTENTS, one per line: name size flags logical length page.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define APFS_NX_MAX_FILE_SYSTEMS 2
struct apfs_dev { void *ctx; uint64_t size; int (*read)(void *,uint64_t,void *,size_t),
    (*read_data)(void *,uint64_t,void *,size_t); };
struct apfs_nx { uint32_t block_size; uint64_t fs_oid[APFS_NX_MAX_FILE_SYSTEMS]; };
struct apfs_vol { int unused; };
struct apfs_inode { uint64_t private_id,size; uint32_t bsd_flags; bool has_dstream,is_sparse; };
struct apfs_extent { uint64_t logical,length,phys; };
struct apfs_xattr { int unused; };

static struct test_extent { char name[96]; uint64_t size; unsigned flags; struct apfs_extent at; } test_extents[8192];
static unsigned test_count;

static int apfs_nx_open(struct apfs_nx *nx,const struct apfs_dev *dev)
{
    (void)dev;
    *nx=(struct apfs_nx){.block_size=4096,.fs_oid={0,1}};
    FILE *f=fopen(getenv("CORAL_TEST_EXTENTS"),"r");
    if (!f) return 1;
    struct test_extent *e=test_extents;
    while (fscanf(f,"%95s %llu %u %llu %llu %llu",e->name,(unsigned long long *)&e->size,&e->flags,
                  (unsigned long long *)&e->at.logical,(unsigned long long *)&e->at.length,
                  (unsigned long long *)&e->at.phys)==6) {
        e++;
        if (++test_count==8191) return 1;
    }
    return fclose(f);
}
static int apfs_vol_open(struct apfs_nx *nx,uint32_t i,struct apfs_vol *v) { (void)v; return !nx->fs_oid[i]; }
static int apfs_path_lookup(struct apfs_vol *v,const char *path,uint64_t *id,uint8_t *type)
{
    (void)v;
    *id=2;
    *type=4;
    return strcmp(path,"/System/Library/Caches/com.apple.dyld");
}
static int apfs_readdir(struct apfs_vol *v,uint64_t dir,int (*cb)(void *,const char *,size_t,uint64_t,uint8_t),void *ctx)
{
    (void)v; (void)dir;
    for (unsigned i=0;i<test_count;i++)
        if (!test_extents[i].at.logical && cb(ctx,test_extents[i].name,strlen(test_extents[i].name),i,8)) return 1;
    return 0;
}
static int apfs_inode_get(struct apfs_vol *v,uint64_t id,struct apfs_inode *out)
{
    (void)v;
    const struct test_extent *e=&test_extents[id];
    *out=(struct apfs_inode){id,e->size,e->flags&1 ? 0x20 : 0,true,(e->flags&2)!=0};
    return 0;
}
static int apfs_xattr_lookup(struct apfs_vol *v,uint64_t id,const char *name,struct apfs_xattr *x)
{
    (void)v; (void)name; (void)x;
    return test_extents[id].flags&4 ? 0 : 2; // ENOENT
}
static int apfs_extent_at(struct apfs_vol *v,uint64_t id,uint64_t off,struct apfs_extent *out)
{
    (void)v;
    for (unsigned i=0;i<test_count;i++) {
        const struct test_extent *e=&test_extents[i];
        if (strcmp(e->name,test_extents[id].name) || off<e->at.logical || off-e->at.logical>=e->at.length) continue;
        *out=e->at;
        return 0;
    }
    return 2;
}
