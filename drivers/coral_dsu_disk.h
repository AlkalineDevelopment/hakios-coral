// SPDX-License-Identifier: APSL-2.0
// Direct HakiOS block-device adapter. Called only in a Coral DSU build.
#pragma once
#include <libkern/crypto/sha2.h>
#include <sys/buf.h>
#include <sys/disk.h>
#include "coral_index.h"
#include "coral_io_stats.h"
#include "coral_dsu_sha2.h"
#include "coral_dsu_digest.h"

extern uint32_t coral_sha2_mask(void);
static struct coral_digest_choice dsu_digest;
bool coral_dsu_arm_digest(void);
bool coral_dsu_arm_digest(void)
{
    return coral_sha2_mask()==0xff &&
        __atomic_load_n(&dsu_digest.checks,__ATOMIC_ACQUIRE)==CORAL_SHA2_CROSSCHECKS;
}

#define DSU_BYTES ((uint64_t)DSU_PAGES*DSU_PAGE)
#define DSU_CHUNK (DSU_GROUP*DSU_PAGE)
_Static_assert(sizeof(coral_hashes)==(DSU_PAGES/DSU_GROUP)*32u,"24B156 digest count");
_Static_assert(CORAL_POOL>=4096+DSU_CHUNK+4,"DMA data and guard");

static void dsu_hash(const uint8_t *data,size_t bytes,uint8_t out[32])
{
    SHA256_CTX ctx;
    SHA256_Init(&ctx);
    SHA256_Update(&ctx,data,bytes);
    SHA256_Final(out,&ctx);
}

static bool dsu_available;
// The terminal display can run with the storage thread stopped. Publish
// completed work without ever taking the disk mutex on the panic path.
static uint64_t dsu_progress;
static uint64_t dsu_timing;
static struct coral_io_stats dsu_stats;
static uint32_t dsu_callers;
uint64_t coral_dsu_timing(void);
uint64_t coral_dsu_timing(void)
{
    return __atomic_load_n(&dsu_timing,__ATOMIC_ACQUIRE);
}

uint64_t coral_dsu_progress(void);
uint64_t coral_dsu_progress(void)
{
    return __atomic_load_n(&dsu_progress,__ATOMIC_ACQUIRE);
}

static void dsu_publish(void)
{
    uint64_t value=(uint64_t)port.report.result<<32 | port.report.verified;
    __atomic_store_n(&dsu_progress,value,__ATOMIC_RELEASE);
}

// The link before (high word) and after startup. Without a readout the low
// word is zero and the high word is link_note. All zero if never tried.
static uint64_t dsu_link;
uint64_t coral_dsu_link(void);
uint64_t coral_dsu_link(void)
{
    return __atomic_load_n(&dsu_link,__ATOMIC_ACQUIRE);
}

static uint8_t dsu_window[DSU_TABLE_ROOM],dsu_sector[DSU_CHUNK];
static struct coral_map dsu_candidate;

static unsigned dsu_metadata(unsigned page,unsigned pages,uint8_t *out)
{
    if (!port.metadata || port.metadata+4096>port.report.data_first ||
        page>=4096 || !pages || pages>4096-page || pages>DSU_GROUP) return 26;
    struct dsu_location r={port.metadata+page,pages};
    return coral_transfer(&port,2,out,&r);
}

#ifdef CORAL_DATA
#include "coral_dsu_live.h"
#else
// Android liblp image files start with one geometry block. As in HakiOS
// dsu_place.c, ignore other allocations and reject conflicting valid maps.
// Work only inside the validated 16 MiB metadata partition. Never export it.
static unsigned dsu_find(void)
{
    struct coral_ufs_report *s=&port.report;
    unsigned rc;
    for (unsigned base=0;base<4096;base+=DSU_GROUP) {
        if ((rc=dsu_metadata(base,DSU_GROUP,dsu_sector))) return rc;
        for (unsigned i=0;i<DSU_GROUP;++i) {
            uint8_t *g=dsu_sector+i*DSU_PAGE;
            if (dsu_u32(g)!=DSU_MAGIC) continue;
            ++s->geometry;
            if (!dsu_geometry(g)) { s->detail=20; continue; }
            unsigned page=base+i+1;
            if (page>=4096) continue;
            if ((rc=dsu_metadata(page,1,dsu_window))) return rc;
            if (dsu_u32(dsu_window)!=0x414c5030u) { s->detail=21; continue; }
            uint32_t hs=dsu_u32(dsu_window+8), bytes=dsu_u32(dsu_window+44);
            if (hs>256 || bytes>DSU_TABLE_ROOM-hs) { s->detail=22; continue; }
            unsigned pages=(hs+bytes+DSU_PAGE-1)/DSU_PAGE;
            if (pages>4096-page) continue;
            for (unsigned j=1;j<pages;j+=DSU_GROUP) {
                unsigned n=pages-j>DSU_GROUP ? DSU_GROUP : pages-j;
                if ((rc=dsu_metadata(page+j,n,dsu_window+j*DSU_PAGE))) return rc;
            }
            s->detail=dsu_parse_table(dsu_window,pages*DSU_PAGE,&dsu_candidate);
            if (s->detail) continue;
            if (port.map.n && (port.map.n!=dsu_candidate.n ||
                memcmp(port.map.runs,dsu_candidate.runs,port.map.n*sizeof(struct coral_extent)))) return 28;
            port.map=dsu_candidate;
            s->extents=port.map.n;
        }
    }
    if (!port.map.n) return 29;
    s->detail=0;
    return 0;
}
#endif

#ifdef CORAL_REWRITE
#if !defined(CORAL_DATA) || defined(CORAL_BENCH)
#error "Only the Data profiles may change the code they read"
#endif
#include "coral_rewrite.h"
#include "coral_rewrite_data.h"
static const struct coral_rewrite_table dsu_rewrite_table={
    .code=coral_code_runs,.patch=coral_patch_runs,.data=(const uint8_t *)coral_patch_data,
    .runs=sizeof(coral_code_runs)/sizeof(coral_code_runs[0]),
    .patches=sizeof(coral_patch_runs)/sizeof(coral_patch_runs[0]),.bytes=sizeof(coral_patch_data)
};
#endif
#include "coral_dsu_reads.h"
#ifdef CORAL_NATIVE
#include "coral_dsu_reserve.h"
#endif
#ifdef CORAL_DATA
#include "coral_data_disk.h"
#endif

void coral_dsu_cache(struct coral_cache_sample *sample);
void coral_dsu_cache(struct coral_cache_sample *sample)
{
    coral_cache_snapshot(&dsu_probe,sample);
#ifdef CORAL_NATIVE
    sample->capacity=__atomic_load_n(&dsu_capacity,__ATOMIC_ACQUIRE);
#endif
}

static uint64_t dsu_batch_report;
uint64_t coral_dsu_sweep(void);
uint64_t coral_dsu_sweep(void)
{
    return __atomic_load_n(&dsu_bench_report,__ATOMIC_ACQUIRE);
}
uint64_t coral_dsu_batches(void);
uint64_t coral_dsu_batches(void)
{
    return __atomic_load_n(&dsu_batch_report,__ATOMIC_ACQUIRE);
}

// CORAL_UFS_LINK: 0 leaves the UIC registers alone, 1 only reads the link,
// 2 also takes up a second idle lane. Before any map, digest or Data access.
static unsigned dsu_link_start(void)
{
#if CORAL_UFS_LINK
    struct coral_ufs_report *s=&port.report;
    unsigned rc=coral_link_setup(&port,CORAL_UFS_LINK==2);
    uint32_t was=s->link ? s->link_was : s->link_note;
    __atomic_store_n(&dsu_link,(uint64_t)was<<32 | s->link,__ATOMIC_RELEASE);
    printf("CORAL UFS LINK was=%08x now=%08x note=%u code=%u us=%u hcs=%x is=%x\n",
           s->link_was,s->link,s->link_note,rc,s->link_us,s->hc_status,s->hc_events);
    return rc;
#else
    return 0;
#endif
}

static bool dsu_prepare_disk(void)
{
    dsu_select_cache(NULL);
    if (!coral_ufs_read(&port)) return false;
    uint32_t saved;
    if (!coral_acquire(&port,&saved)) return false;
    struct coral_ufs_report *s=&port.report;
    unsigned rc=27;
    if (s->matched==15 && s->mirrors==1 && s->slots==15 && s->data_first==2482176 &&
        s->data_last==31209466 && s->usable_last==s->data_last && s->backup_gap==4 &&
        !(rc=dsu_link_start())) {
#ifdef CORAL_DATA
        rc=coral_live_maps();
        s->extents=port.map.n;
        s->geometry=rc ? 0 : 1;
#else
        rc=dsu_find();
#endif
    }
    memset(dsu_window,0,sizeof(dsu_window));
    memset(dsu_sector,0,sizeof(dsu_sector));
    memset(&dsu_candidate,0,sizeof(dsu_candidate));
    const unsigned pages[]={0,CORAL_ROOT_PAGES,CORAL_ROOT_PAGES+CORAL_OS_PAGES,DSU_PAGES-DSU_GROUP};
    for (unsigned i=0;!rc && i<4;i++) {
        unsigned g=pages[i]/DSU_GROUP;
        struct dsu_line *line=&dsu_cache[g%DSU_LINES];
        rc=dsu_fill(g,line);
        if (!rc && i<3 && memcmp(line->bytes+32,"NXSB",4)) rc=34;
    }
    uint32_t test=0;
    if (!rc && PE_parse_boot_argn("coral_qtest",&test,sizeof(test)) && test==1) {
        rc=dsu_queue_check();
        dsu_digest.enabled=rc==0;
        memset(dsu_sector,0,sizeof(dsu_sector));
        memset(dsu_small,0,sizeof(dsu_small));
        dsu_cache_init();
    }
#ifdef CORAL_DATA
    if (!rc) rc=coral_var_start();
    memset(dsu_sector,0,sizeof(dsu_sector));
    memset(coral_var_page,0,sizeof(coral_var_page));
#endif
    port.report.result=rc;
    return coral_release(&port,saved);
}

#ifdef CORAL_REWRITE
static unsigned dsu_rewrite_start(void)
{
    uint32_t wanted=2;
    uint8_t index[32];
    bool on,found=PE_parse_boot_argn("coral_rewrite",&wanted,sizeof(wanted));
    dsu_hash((const uint8_t *)coral_hashes,sizeof(coral_hashes),index);
    unsigned rc=coral_rewrite_admit(found,wanted,index,coral_rewrite_index,&dsu_rewrite_table,DSU_BYTES,&on);
    if (rc || !on) return rc;
    // The identity reads can remain in the small cache without the queue test.
    dsu_select_cache(NULL);
    __atomic_store_n(&dsu_rewriting,true,__ATOMIC_RELEASE);
    return 0;
}

static int coral_rewrite_status SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp,arg1,arg2)
    uint32_t on=dsu_available && __atomic_load_n(&dsu_rewriting,__ATOMIC_ACQUIRE);
    return SYSCTL_OUT(req,&on,sizeof(on));
}
SYSCTL_PROC(_kern_hakios, OID_AUTO, coral_rewrite, CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL,0,coral_rewrite_status,"I","System code is rewritten for ARMv8.2 as it is read");
#endif

// Completed fills for the display. Zero ticks also means switched off.
void coral_dsu_rewrites(bool *on,unsigned *groups,uint64_t *words,uint64_t *ticks);
void coral_dsu_rewrites(bool *on,unsigned *groups,uint64_t *words,uint64_t *ticks)
{
    *on=false;
    *groups=0;
    *words=*ticks=0;
#ifdef CORAL_REWRITE
    *on=__atomic_load_n(&dsu_rewriting,__ATOMIC_ACQUIRE);
    *groups=__atomic_load_n(&dsu_rewrite_groups,__ATOMIC_RELAXED);
    *words=__atomic_load_n(&dsu_rewrite_words,__ATOMIC_RELAXED);
    *ticks=__atomic_load_n(&dsu_rewrite_ticks,__ATOMIC_RELAXED);
#endif
}

static int dsu_open(dev_t dev,int flags,__unused int type,__unused proc_t p)
{
    if (!dsu_available || minor(dev)) return ENXIO;
    return flags&FWRITE ? EROFS : 0;
}

static int dsu_ioctl(__unused dev_t dev,u_long cmd,caddr_t data,
                     __unused int flags,__unused proc_t p)
{
    switch (cmd) {
    case DKIOCGETBLOCKSIZE: *(uint32_t *)data=512; return 0;
    case DKIOCSETBLOCKSIZE: return *(uint32_t *)data==512 ? 0 : EINVAL;
    case DKIOCGETBLOCKCOUNT: *(uint64_t *)data=DSU_BYTES/512; return 0;
    case DKIOCISWRITABLE: *(uint32_t *)data=0; return 0;
    default: return ENOTTY;
    }
}

static int dsu_size(__unused dev_t dev) { return 512; }

// Exactly the same controller and cache path for the block adapter and
// the private diagnostic. Caller holds the disk mutex and checks bounds.
static int dsu_read_locked(uint8_t *dst,uint64_t off,size_t len)
{
    if (port.report.result) return EIO;
    uint32_t saved=0;
    int err=0;
    for (size_t left=len;left;) {
        unsigned g=(unsigned)(off/DSU_CHUNK),at=(unsigned)(off%DSU_CHUNK);
        uint8_t *bytes=dsu_wide_hit(g,true);
        if (!bytes) {
            if (dsu_cache[g%DSU_LINES].tag!=g+1) {
                if (!saved && !coral_acquire(&port,&saved)) { err=EIO; break; }
                port.report.result=dsu_demand(g,left+at);
                if (port.report.result) { err=EIO; break; }
            }
            bytes=dsu_promote(g,left+at);
            if (!bytes) { port.report.result=43; err=EIO; break; }
        }
        size_t n=DSU_CHUNK-at;
        if (n>left) n=left;
        memcpy(dst+len-left,bytes+at,n);
#ifndef CORAL_BENCH
        if (port.measure) coral_cache_use(&dsu_probe,g);
#endif
        left-=n;
        off+=n;
    }
    if (saved && !coral_release(&port,saved)) err=EIO;
    if (saved || err) dsu_publish();
    return err;
}

#ifdef CORAL_BENCH
#include "coral_dsu_bench.h"
#endif

static void dsu_strategy(buf_t bp)
{
    int err=0;
    size_t len=buf_count(bp);
    uint8_t *dst=(uint8_t *)buf_dataptr(bp);
    uint64_t sector=(uint64_t)buf_blkno(bp);
    size_t left=len;
    if (!(buf_flags(bp)&B_READ)) err=EROFS;
    else if (!dsu_available || !dst || sector>DSU_BYTES/512 ||
             len>DSU_BYTES-sector*512) err=EINVAL;
    else {
        uint64_t off=sector*512;
        unsigned depth=__atomic_add_fetch(&dsu_callers,1,__ATOMIC_RELAXED);
        unsigned joined=dsu_depth>1 && len ? dsu_join(off,len) : CORAL_QMAX;
        uint64_t before=port.measure ? coral_ticks() : 0;
        lck_mtx_lock(&coral_storage_lock);
        uint64_t start=coral_ticks(), prior=port.doorbell_ticks;
        dsu_leave(joined);
        dsu_stats.requests++;
        if (depth>1) dsu_stats.overlapped++;
        if (depth>dsu_stats.peak) dsu_stats.peak=depth;
        unsigned fills=port.report.verified;
        err=dsu_read_locked(dst,off,len);
        if (!err) left=0;
        if (port.measure && !err)
            coral_cache_request(&dsu_probe,port.report.verified!=fills,start-before,len,
                                port.cleared,port.clear_ticks);
        dsu_stats.wait+=port.doorbell_ticks-prior;
        dsu_stats.busy+=coral_ticks()-start;
        __atomic_store_n(&dsu_batch_report,((uint64_t)dsu_batch_peak<<32)|dsu_extra_groups,__ATOMIC_RELEASE);
        __atomic_store_n(&dsu_timing,coral_io_encode(&dsu_stats),__ATOMIC_RELEASE);
        __atomic_sub_fetch(&dsu_callers,1,__ATOMIC_RELAXED);
        lck_mtx_unlock(&coral_storage_lock);
        if (err) { memset(dst,0,len); left=len; }
    }
    buf_setresid(bp,(int)left);
    buf_seterror(bp,err);
    buf_biodone(bp);
}

static const struct bdevsw dsu_blocks={
    .d_open=dsu_open,.d_close=coral_close,.d_strategy=dsu_strategy,
    .d_ioctl=dsu_ioctl,.d_dump=eno_dump,.d_psize=dsu_size,.d_type=D_DISK
};
#ifdef CORAL_DATA
static const struct bdevsw coral_var_blocks={
    .d_open=coral_var_open,.d_close=coral_close,.d_strategy=coral_var_strategy,
    .d_ioctl=coral_var_ioctl,.d_dump=eno_dump,.d_psize=coral_var_size,.d_type=D_DISK
};
#endif
static const struct cdevsw dsu_chars={
    .d_open=dsu_open,.d_close=coral_close,.d_read=eno_rdwrt,.d_write=eno_rdwrt,
    .d_ioctl=dsu_ioctl,.d_stop=eno_stop,.d_reset=eno_reset,.d_select=eno_select,
    .d_mmap=eno_mmap,.d_strategy=eno_strat,.d_reserved_1=eno_getc,.d_reserved_2=eno_putc,.d_type=D_DISK
};

#if defined(CORAL_DATA) && defined(CORAL_NATIVE)
// iokit/Kernel/BoardMedia.cpp of HakiOS common. System and Data together are
// all the storage that iOS has.
extern int hakios_media_publish(const char *name,uint64_t bytes,uint32_t block,int major,int minor);
static dev_t coral_media_device;
static void coral_media(__unused thread_call_param_t a,__unused thread_call_param_t b)
{
    (void)hakios_media_publish("disk0",DSU_BYTES+CORAL_VAR_BYTES,DSU_PAGE,major(coral_media_device),
                               minor(coral_media_device));
}
#endif

static void dsu_register(void)
{
    bool ok=dsu_prepare_disk();
    memset(port.pair,0,sizeof(port.pair));
    memset(port.backup,0,sizeof(port.backup));
    if (!ok) return;
#ifdef CORAL_REWRITE
    // Data keeps its owner record, which names the original digests.
    port.report.result=dsu_rewrite_start();
    if (port.report.result) return;
#endif
    port.report.result=35;
    int b=bdevsw_add(-1,&dsu_blocks);
    if (b<0) return;
    int c=cdevsw_add_with_bdev(-1,&dsu_chars,b);
    if (c<0 || !devfs_make_node(makedev(b,0),DEVFS_BLOCK,UID_ROOT,GID_WHEEL,0400,"rcoralsys")) {
        if (c>=0) (void)cdevsw_remove(c,&dsu_chars);
        (void)bdevsw_remove(b,&dsu_blocks);
        return;
    }
#ifdef CORAL_DATA
    int v=bdevsw_add(-1,&coral_var_blocks);
    if (v<0 || !devfs_make_node(makedev(v,1),DEVFS_BLOCK,UID_ROOT,GID_WHEEL,0600,"coraldata")) {
        if (v>=0) (void)bdevsw_remove(v,&coral_var_blocks);
        port.report.result=94;
        return;
    }
#endif
    port.report.result=0;
#if defined(CORAL_DATA) && defined(CORAL_NATIVE)
    // Settings takes the phone's capacity from an IOMedia named disk0. Without
    // one it subtracts the free space from nothing. IOKit is up by then.
    coral_media_device=makedev(b,0);
    thread_call_t media=thread_call_allocate(coral_media,NULL);
    if (media) {
        uint64_t when;
        clock_interval_to_deadline(5,NSEC_PER_SEC,&when);
        thread_call_enter_delayed(media,when);
    }
#endif
    // Begin after all identity checks, reference reads and the depth sweep.
    uint32_t trace=0;
    port.measure=PE_parse_boot_argn("coral_bar_log",&trace,sizeof(trace)) && trace==1;
#if defined(CORAL_NATIVE) && !defined(CORAL_BENCH)
    // Only after queue validation. No pending requests at initial registration.
    dsu_reclaim=thread_call_allocate(dsu_low_memory,NULL);
    if (dsu_reclaim && port.measure && dsu_digest.enabled && !dsu_alloc_slabs()) {
        dsu_select_cache(dsu_slabs);
        __atomic_store_n(&dsu_capacity,1024,__ATOMIC_RELEASE);
    } else {
        dsu_release_slabs();
    }
#endif
    dsu_available=true;
}
