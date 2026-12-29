// SPDX-License-Identifier: MIT
// The complete Data disk adapter against a register model. The kernel's
// buffer, sysctl and lock interfaces are inert. No media, no live device.
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/param.h>
#include <sys/types.h>
#include <CommonCrypto/CommonDigest.h>
#include "../drivers/coral_dsu_queue.h"

#undef B_READ
enum { B_READ=1,B_CLUSTER=2,VM_PROT_READ=1,VM_PROT_DEFAULT=3 };
#define SYSCTL_HANDLER_ARGS (void *oidp,void *arg1,int arg2,void *req)
#define SYSCTL_OUT(req,p,n) ((void)(req),(void)(p),(int)(n))
#define SYSCTL_PROC(...) extern int unused_sysctl
#define DSU_CHUNK (DSU_GROUP*DSU_PAGE)
enum { DKIOCGETBLOCKSIZE=1,DKIOCSETBLOCKSIZE,DKIOCGETPHYSICALBLOCKSIZE,DKIOCGETBLOCKCOUNT,
       DKIOCISWRITABLE,DKIOCGETMAXBLOCKCOUNTREAD,DKIOCGETMAXBLOCKCOUNTWRITE,
       DKIOCSYNCHRONIZE,DKIOCSYNCHRONIZECACHE };
#ifndef __unused
#define __unused __attribute__((unused))
#endif
#ifndef FREAD
#define FREAD 1
#endif
typedef void *proc_t;
struct buf { uint64_t blk; unsigned count,resid; int flags,error,done; uint8_t *bytes; };
typedef struct buf *buf_t;
static uint64_t buf_blkno(buf_t b) { return b->blk; }
static unsigned buf_count(buf_t b) { return b->count; }
static int buf_flags(buf_t b) { return b->flags; }
static int buf_map_range_with_prot(buf_t b,caddr_t *p,int prot)
{
    assert(prot==(b->flags&B_READ ? VM_PROT_DEFAULT : VM_PROT_READ));
    *p=(caddr_t)b->bytes;
    return 0;
}
static void buf_unmap_range(buf_t b) { (void)b; }
static void buf_setresid(buf_t b,unsigned n) { b->resid=n; }
static void buf_seterror(buf_t b,int e) { b->error=e; }
static void buf_biodone(buf_t b) { ++b->done; }
static int proc_selfpid(void) { return 1; }
static int coral_storage_lock,locked;
static void lck_mtx_lock(int *l) { assert(l==&coral_storage_lock && !locked++); }
static void lck_mtx_unlock(int *l) { assert(l==&coral_storage_lock && locked--==1); }

#define ORIGINAL 0x93000000u
#define WORK 0x80094000u
#define SECOND 19200000ull
#define FIRST 5000000u
static struct coral_port port;
static struct coral_map coral_data_map;
static struct { bool enabled; } dsu_digest={true};
static uint8_t coral_hashes[2][32];
static bool dsu_available=true;
static unsigned published;
static void dsu_publish(void) { ++published; }
static void dsu_hash(const uint8_t *p,size_t n,uint8_t out[32]) { CC_SHA256(p,(CC_LONG)n,out); }
#include "../drivers/coral_data_disk.h"

static _Alignas(16384) uint32_t dma[CORAL_POOL/4];
static uint32_t regs[64],rings;
static uint8_t media[64][DSU_PAGE];
static uint64_t ticks,rung;
static enum { GOOD,DESCHEDULED,SLOW,STUCK } fault;
static bool polled;
#define R(r) regs[(r)/4]

static void finish(void)
{
    struct trd tr;
    struct ucd uc;
    coral_dma_in(&tr,dma,sizeof(tr));
    coral_dma_in(&uc,dma+256,sizeof(uc));
    unsigned n=uc.command[24],page=coral_capacity_word(uc.command+18)-CORAL_VAR_FIRST-FIRST;
    if (uc.command[16]!=0x35) {
        assert((uc.command[16]==0x28 || uc.command[16]==0x2a) && n && page+n<=64);
        if (uc.command[16]==0x2a) memcpy(media[page],dma+1024,n*DSU_PAGE);
        else memcpy(dma+1024,media[page],n*DSU_PAGE);
    }
    tr.status=0;
    uc.response[0]=0x21;
    uc.response[3]=3;
    coral_dma_out(dma,&tr,sizeof(tr));
    coral_dma_out(dma+256,&uc,sizeof(uc));
    R(HC_DB)=0;
}

static uint32_t coral_reg(struct coral_port *p,unsigned off)
{
    assert(p==&port && off<sizeof(regs));
    if (off==HC_DB && R(HC_DB)) {
        polled=true;
        if (fault==GOOD || (fault==SLOW && ticks-rung>=3*SECOND)) finish();
    }
    return R(off);
}
static void coral_fence(void) {}
static uint64_t coral_ticks(void)
{
    if (fault==DESCHEDULED && polled && R(HC_DB)) { finish(); ticks+=9*SECOND; }
    return ticks+=fault==STUCK || fault==SLOW ? SECOND/2 : 100;
}
static void coral_ring_slot_zero(struct coral_port *p)
{
    assert(p==&port && R(HC_LIST)==WORK && !R(HC_DB) && locked);
    ++rings;
    polled=false;
    R(HC_DB)=1;
    rung=ticks;
}
static void coral_ring_reads(struct coral_port *p,uint32_t mask) { (void)p; (void)mask; assert(0); }
static void coral_run_queue(struct coral_port *p,uint32_t run) { (void)p; R(HC_RUN)=run; }
static void coral_queue_address(struct coral_port *p,uint32_t a)
{
    assert(p==&port && !R(HC_RUN) && !R(HC_DB) && (a==WORK || a==ORIGINAL));
    R(HC_LIST)=a;
}

static void reset(void)
{
    memset(regs,0,sizeof(regs));
    memset(dma,0,sizeof(dma));
    memset(&port,0,sizeof(port));
    port.dma=dma; port.regs=regs; port.physical=WORK;
    R(HC_HCE)=R(HC_RUN)=1; R(HC_HCS)=0x10f; R(HC_LIST)=ORIGINAL;
    R(HC_CAP)=0x1587031f; R(HC_VER)=0x300;
    coral_data_map=(struct coral_map){.n=1};
    coral_data_map.runs[0]=(struct coral_extent){0,FIRST,CORAL_VAR_PAGES};
    coral_data=(struct coral_data_report){.state=2};
    fault=GOOD;
    ticks=rings=published=0;
}

static int transfer(int flags,unsigned page,unsigned bytes,uint8_t *data)
{
    struct buf b={.blk=page,.count=bytes,.flags=flags,.bytes=data};
    coral_var_strategy(&b);
    assert(b.done==1 && b.resid==(b.error ? bytes : 0) && !locked);
    return b.error;
}

int main(void)
{
    static uint8_t in[2*DSU_CHUNK],out[2*DSU_CHUNK];
    (void)dsu_geometry; (void)coral_var_maps; (void)coral_ufs_read; (void)coral_var_start;
    (void)coral_queue_read; (void)coral_data_status; (void)coral_var_open;
    (void)coral_var_size; (void)coral_var_seed; (void)coral_batch_data;
    for (unsigned i=0;i<sizeof(in);i++) in[i]=(uint8_t)(i*7+i/4096);
    // Write, flush and read with a poller that loses the CPU for nine
    // seconds, and with commands that take three.
    for (unsigned f=GOOD;f<=SLOW;f++) {
        reset();
        memset(media,0,sizeof(media));
        fault=f;
        assert(!transfer(0,4,sizeof(in),in));
        assert(!coral_var_ioctl(1,DKIOCSYNCHRONIZE,NULL,0,NULL));
        memset(out,0,sizeof(out));
        assert(!transfer(B_READ,4,sizeof(out),out) && !memcmp(in,out,sizeof(in)));
        assert(rings==5 && coral_data.flushes==1 && !coral_data.code && !published);
        assert(!port.report.result && R(HC_LIST)==ORIGINAL && port.report.restored==3);
    }
    // A doorbell still set after five seconds stays quarantined. No later
    // read, write or flush may touch the controller or its DMA pages.
    for (unsigned kind=0;kind<3;kind++) {
        reset();
        fault=STUCK;
        int err=kind==2 ? coral_var_ioctl(1,DKIOCSYNCHRONIZECACHE,NULL,0,NULL) :
            transfer(kind ? B_READ : 0,4,4096,out);
        assert(err==EIO && port.report.result==13 && coral_data.code==13 && published==1);
        assert(ticks-rung>=5*SECOND && ticks-rung<7*SECOND);
        assert(port.report.issued==1 && port.report.pending==1 && port.report.hc_status==0x10f);
        assert(R(HC_LIST)==WORK && R(HC_DB)==1 && dma[256]);
        fault=GOOD;
        assert(transfer(B_READ,4,4096,out)==EIO && transfer(0,4,4096,in)==EIO && rings==1);
    }
    puts("PASS Data write, flush and read across a preempted poller and slow media, stuck command quarantine");
}
