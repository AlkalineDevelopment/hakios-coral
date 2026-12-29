// SPDX-License-Identifier: APSL-2.0
// Coral APFS Data. System and Data share the same queue ownership lock,
// never a cache line. Controller errors latch until a full reset.
#pragma once
#include "coral_data_request.h"
#include "coral_data_report.h"
#include "coral_var_image.h"
static uint8_t coral_var_page[DSU_PAGE],coral_var_owner[DSU_PAGE];
static struct coral_data_report coral_data;
static unsigned coral_var_sector=DSU_PAGE;
// Separate clustered file writeback from other device traffic. This is
// sampled only by the panel. Keep PID 1's disk report ABI unchanged.
static uint64_t coral_cluster_bytes;
uint64_t coral_cluster_writes(void);
uint64_t coral_cluster_writes(void)
{
    return __atomic_load_n(&coral_cluster_bytes,__ATOMIC_RELAXED);
}

struct coral_data_report coral_data_snapshot(void);
struct coral_data_report coral_data_snapshot(void)
{
    return (struct coral_data_report){
        .reads=__atomic_load_n(&coral_data.reads,__ATOMIC_RELAXED),
        .writes=__atomic_load_n(&coral_data.writes,__ATOMIC_RELAXED),
        .ticks=__atomic_load_n(&coral_data.ticks,__ATOMIC_RELAXED),
        .flushes=__atomic_load_n(&coral_data.flushes,__ATOMIC_RELAXED),
        .state=__atomic_load_n(&coral_data.state,__ATOMIC_ACQUIRE),
        .code=__atomic_load_n(&coral_data.code,__ATOMIC_ACQUIRE)};
}
static int coral_data_status SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp,arg1,arg2)
    struct coral_data_report r=coral_data_snapshot();
    return SYSCTL_OUT(req,&r,sizeof(r));
}
SYSCTL_PROC(_kern_hakios, OID_AUTO, coral_data, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL,0,coral_data_status,"S,coral_data_report","DSU Data mount and media activity");

// 64 KiB max per command. Page zero can only be written once by the
// provisioning path with the exact owner record. Count zero is a flush.
static unsigned coral_var_submit(unsigned page,unsigned n,const uint8_t *src)
{
    const bool owner=n && !page;
    if (n>DSU_GROUP || (n && !src) || (!n && src) || (owner &&
        (src!=coral_var_owner || n!=1 || coral_data.state))) return 80;
    const uint32_t cmd=port.physical+1024,data=port.physical+4096,guard=0x30baf14a;
    struct trd tr;
    struct ucd uc;
    if (!coral_queue_is(&port,port.physical) || !coral_ready(&port) ||
        !coral_var_prepare(&tr,&uc,&coral_data_map,page,n,cmd,data)) return 81;
    unsigned bytes=n*DSU_PAGE,last=1024+bytes/4;
    if (port.used<(last+1)*4) port.used=(last+1)*4;
    if (bytes) memcpy((void *)(port.dma+1024),src,bytes);
    coral_dma_out(port.dma,&tr,sizeof(tr));
    coral_dma_out(port.dma+256,&uc,sizeof(uc));
    port.dma[256+sizeof(uc)/4]=guard;
    port.dma[last]=guard;
    coral_fence();
    coral_dma_in(&tr,port.dma,sizeof(tr));
    coral_dma_in(&uc,port.dma+256,sizeof(uc));
    if (!coral_var_allowed(&tr,&uc,&coral_data_map,page,n,cmd,data,owner) ||
        !coral_ready(&port) || !coral_queue_is(&port,port.physical)) return 82;
    uint64_t start=coral_ticks();
    coral_ring_slot_zero(&port);
    ++port.report.commands;
    while (coral_reg(&port,HC_DB)&1) if (coral_ticks()-start>=19200000u*5) return 13;
    coral_fence();
    port.doorbell_ticks+=coral_ticks()-start;
    if (!coral_queue_is(&port,port.physical) || !coral_ready(&port) ||
        port.dma[256+sizeof(uc)/4]!=guard || port.dma[last]!=guard) return 83;
    coral_dma_in(&tr,port.dma,sizeof(tr));
    coral_dma_in(&uc,port.dma+256,sizeof(uc));
    unsigned rc=coral_slot_completion(&tr,&uc,3);
    if (!rc) {
        if (n) __atomic_fetch_add(&coral_data.writes,bytes,__ATOMIC_RELAXED);
        else __atomic_fetch_add(&coral_data.flushes,1,__ATOMIC_RELAXED);
    }
    return rc;
}

static unsigned coral_var_read(unsigned page,unsigned n,uint8_t *out)
{
    struct dsu_location r={.count=n};
    if (!n || n>DSU_GROUP || coral_var_run(&coral_data_map,page,n,&r.lba)!=n) return 84;
    unsigned rc=coral_transfer(&port,2,out,&r);
    if (!rc) __atomic_fetch_add(&coral_data.reads,n*DSU_PAGE,__ATOMIC_RELAXED);
    return rc;
}

// A private copy of mkvarapfs' empty case-sensitive volume. Write only
// allocated metadata blocks, synchronize, then compare each block on media.
#ifdef CORAL_DATA_INIT
static unsigned coral_var_seed_io(bool check)
{
    for (unsigned i=0;i<sizeof(coral_var_seed)/sizeof(coral_var_seed[0]);++i) {
        unsigned page=1+coral_var_seed[i].page,remaining=coral_var_seed[i].count;
        unsigned at=coral_var_seed[i].offset;
        if (!page || page>=CORAL_VAR_PAGES || !remaining || remaining>CORAL_VAR_PAGES-page ||
            at>=sizeof(coral_var_image)/4096 || remaining>sizeof(coral_var_image)/4096-at) return 85;
        while (remaining) {
            uint32_t lba;
            unsigned n=coral_var_run(&coral_data_map,page,MIN(remaining,DSU_GROUP),&lba);
            if (!n) return 85;
            const uint8_t *src=coral_var_image+at*4096u;
            unsigned rc=check ? coral_var_read(page,n,dsu_sector) : coral_var_submit(page,n,src);
            if (rc) return rc;
            if (check && memcmp(dsu_sector,src,n*4096u)) return 86;
            remaining-=n; at+=n; page+=n;
        }
    }
    return 0;
}
#endif

static unsigned coral_var_start(void)
{
    if (!coral_data_map.n || port.report.data_first!=CORAL_VAR_FIRST ||
        port.report.data_last!=CORAL_VAR_FIRST+DSU_DATA_PAGES-1 || !dsu_digest.enabled) return 87;
    // Bind this allocation to this exact System and to this local template.
    // A missing template or a different allocation cannot silently reformat it.
    memcpy(coral_var_owner,"CORAL-DATA-24B156-V1",20);
    dsu_hash((const uint8_t *)coral_hashes,sizeof(coral_hashes),coral_var_owner+32);
    dsu_hash((const uint8_t *)coral_data_map.runs,coral_data_map.n*sizeof(struct coral_extent),
             coral_var_owner+64);
    memcpy(coral_var_owner+96,coral_var_image+72,16);
    unsigned rc=coral_var_read(0,1,coral_var_page);
    if (rc) return rc;
    unsigned state=2;
    if (memcmp(coral_var_page,coral_var_owner,4096)) {
#ifdef CORAL_DATA_INIT
        // Android's PartitionInstaller::Format zeros the first 4 KiB.
        // Never adopt an existing or interrupted volume as a blank disk.
        for (unsigned i=0;i<4096;i++) if (coral_var_page[i]) return 88;
        if ((rc=coral_var_read(1,1,coral_var_page))) return rc;
        if (!memcmp(coral_var_page+32,"NXSB",4)) return 89;
        if ((rc=coral_var_seed_io(false)) || (rc=coral_var_submit(0,0,NULL)) ||
            (rc=coral_var_seed_io(true)) || (rc=coral_var_submit(0,1,coral_var_owner)) ||
            (rc=coral_var_submit(0,0,NULL)) || (rc=coral_var_read(0,1,coral_var_page))) return rc;
        if (memcmp(coral_var_page,coral_var_owner,4096)) return 90;
        state=1;
#else
        return 88;
#endif
    }
    if ((rc=coral_var_read(1,1,coral_var_page))) return rc;
    if (memcmp(coral_var_page+32,"NXSB",4) || dsu_u32(coral_var_page+36)!=4096 ||
        dsu_u64(coral_var_page+40)!=CORAL_VAR_BLOCKS ||
        memcmp(coral_var_page+72,coral_var_owner+96,16)) return 91;
    __atomic_store_n(&coral_data.state,state,__ATOMIC_RELEASE);
    return 0;
}

// Whole pages go straight between the UPL mapping and the DMA window.
// A partial first or last page has its own read-modify-write under the
// same storage mutex. No caller can race another half-page update.
static unsigned coral_var_bytes_io(bool write,uint64_t offset,uint8_t *bytes,size_t len)
{
    if (offset>CORAL_VAR_BYTES || len>CORAL_VAR_BYTES-offset) return 92;
    while (len) {
        unsigned page=(unsigned)(offset/4096)+1,skip=(unsigned)(offset&4095);
        unsigned rc,take;
        if (skip || len<4096) {
            take=(unsigned)MIN(len,4096u-skip);
            if ((rc=coral_var_read(page,1,coral_var_page))) return rc;
            if (write) {
                memcpy(coral_var_page+skip,bytes,take);
                if ((rc=coral_var_submit(page,1,coral_var_page))) return rc;
            } else memcpy(bytes,coral_var_page+skip,take);
        } else {
            uint32_t lba;
            unsigned n=coral_var_run(&coral_data_map,page,(unsigned)MIN(len/4096,DSU_GROUP),&lba);
            if (!n) return 93;
            rc=write ? coral_var_submit(page,n,bytes) : coral_var_read(page,n,bytes);
            if (rc) return rc;
            take=n*4096;
        }
        bytes+=take; offset+=take; len-=take;
    }
    return 0;
}

static int coral_var_io(bool write,uint64_t off,uint8_t *bytes,size_t len)
{
    uint32_t original=0;
    lck_mtx_lock(&coral_storage_lock);
    uint64_t start=coral_ticks();
    bool ok=coral_acquire(&port,&original);
    if (ok) {
        port.report.result=bytes ? coral_var_bytes_io(write,off,bytes,len) : coral_var_submit(0,0,NULL);
        ok=coral_release(&port,original);
    }
    __atomic_fetch_add(&coral_data.ticks,coral_ticks()-start,__ATOMIC_RELAXED);
    if (!ok) {
        __atomic_store_n(&coral_data.code,port.report.result,__ATOMIC_RELEASE);
        dsu_publish();
    }
    lck_mtx_unlock(&coral_storage_lock);
    return ok ? 0 : EIO;
}

static int coral_var_open(dev_t dev,int flags,__unused int type,__unused proc_t p)
{
    if (!dsu_available || minor(dev)!=1 || !coral_data.state) return ENXIO;
    // PID 1 mounts the volume. No raw or character writer is published.
    return proc_selfpid()==1 && (flags&FREAD) ? 0 : EPERM;
}
static int coral_var_size(__unused dev_t dev) { return (int)coral_var_sector; }
static int coral_var_ioctl(dev_t dev,u_long cmd,caddr_t data,__unused int flags,__unused proc_t p)
{
    if (!dsu_available || minor(dev)!=1) return ENXIO;
    switch (cmd) {
    case DKIOCGETBLOCKSIZE: *(uint32_t *)data=coral_var_sector; return 0;
    case DKIOCSETBLOCKSIZE: {
        uint32_t v=*(uint32_t *)data;
        if (proc_selfpid()!=1 || v<512 || v>4096 || (v&(v-1))) return EINVAL;
        coral_var_sector=v; return 0;
    }
    case DKIOCGETPHYSICALBLOCKSIZE: *(uint32_t *)data=4096; return 0;
    case DKIOCGETBLOCKCOUNT: *(uint64_t *)data=CORAL_VAR_BYTES/coral_var_sector; return 0;
    case DKIOCISWRITABLE: *(uint32_t *)data=1; return 0;
    case DKIOCGETMAXBLOCKCOUNTREAD:
    case DKIOCGETMAXBLOCKCOUNTWRITE: *(uint64_t *)data=DSU_CHUNK/coral_var_sector; return 0;
    case DKIOCSYNCHRONIZE:
    case DKIOCSYNCHRONIZECACHE: return coral_var_io(false,0,NULL,0);
    default: return ENOTTY;
    }
}

static void coral_var_strategy(buf_t bp)
{
    uint64_t blk=(uint64_t)buf_blkno(bp);
    unsigned size=coral_var_sector,len=buf_count(bp);
    int err=EINVAL;
    if (dsu_available && blk<=CORAL_VAR_BYTES/size && len<=CORAL_VAR_BYTES-blk*size) {
        caddr_t mapped;
        // A disk write only *reads* the UPL. On ARM a writable kernel
        // alias sets PP_ATTR_MODIFIED at map time, even without a store.
        // That can feed the same pages back into APFS's next dirty push.
        // Keep the range-exclusive mapping and let VM track real writers.
        int flags=buf_flags(bp);
        bool write=!(flags&B_READ);
        err=buf_map_range_with_prot(bp,&mapped,write ? VM_PROT_READ : VM_PROT_DEFAULT);
        if (!err) {
            err=mapped ? coral_var_io(write,blk*size,(uint8_t *)mapped,len) : EINVAL;
            buf_unmap_range(bp);
            if (!err && write && (flags&B_CLUSTER))
                __atomic_fetch_add(&coral_cluster_bytes,len,__ATOMIC_RELAXED);
        }
    }
    buf_setresid(bp,err ? len : 0);
    if (err) buf_seterror(bp,err);
    buf_biodone(bp);
}
