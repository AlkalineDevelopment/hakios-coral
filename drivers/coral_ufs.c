// SPDX-License-Identifier: APSL-2.0
// Coral direct boot only. The firmware's queue is idle and no other XNU
// storage driver is permitted to own this controller during the trial.
#include "coral_ufs_profile.h"
void coral_ufs_init(void);

#if CORAL_UFS_DRIVER
#include <kern/locks.h>
#include <libkern/libkern.h>
#include <machine/machine_routines.h>
#include <miscfs/devfs/devfs.h>
#include <pexpert/pexpert.h>
#include <sys/conf.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/kauth.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include <sys/uio.h>
#include <sys/vnode.h>
#include "kernel.h"
#include "board.h"
#include "kconfig.h"
#if CORAL_DSU
#include <arm/pmap_public.h>
// HakiOS's explicit non-cacheable RAM window outside the XNU aperture.
// The physical loader owns the whole aligned range through reset.
extern pmap_paddr_t hakios_normal_nc_lo, hakios_normal_nc_hi;
#endif
#if CONFIG_QCOM_UFS || CONFIG_VIRTIO_BLK || CONFIG_SPARSE_IMAGE
#error "Coral direct UFS diagnostic requires exclusive controller ownership"
#endif

// Namespace the same C sources as the standalone GPT probe.
#define primary coral_gpt_primary
#define partitions coral_gpt_partitions
#define crc32 coral_gpt_crc32
#define prepare_request coral_prepare_request
#define permitted coral_permitted
#define completion coral_completion
#include "coral_gpt_impl.h"
#include "coral_request_impl.h"
#include "coral_ufs_io.h"
#undef primary
#undef partitions
#undef crc32
#undef prepare_request
#undef permitted
#undef completion

static LCK_GRP_DECLARE(coral_storage_group,"coral-storage");
static LCK_MTX_DECLARE(coral_storage_lock,&coral_storage_group);
static struct coral_port port;

static void coral_fence(void) { __asm__ volatile("dsb sy" ::: "memory"); }
static uint64_t coral_ticks(void)
{
    uint64_t t;
    // Darwin arm64 treats a semicolon as a line comment. Keep the
    // counter read on its own line, including in the linked kernel.
    __asm__ volatile("isb\n\tmrs %0,cntvct_el0" : "=r"(t) :: "memory");
    return t;
}
static uint32_t coral_reg(struct coral_port *p,unsigned off)
{
    uint32_t value=p->regs[off/4];
    coral_fence();
    return value;
}
static void coral_run_queue(struct coral_port *p,uint32_t run)
{
    coral_fence();
    p->regs[HC_RUN/4]=run;
    coral_fence();
}
static void coral_queue_address(struct coral_port *p,uint32_t addr)
{
    coral_fence();
    p->regs[HC_LIST/4]=addr;
    coral_fence();
    p->regs[HC_LIST_HI/4]=0;
    coral_fence();
}
static void coral_ring_slot_zero(struct coral_port *p)
{
    coral_fence();
    p->regs[HC_DB/4]=1;
    coral_fence();
}

#if CORAL_DSU
#include "coral_dsu_queue.h"
static void coral_ring_reads(struct coral_port *p,uint32_t mask)
{
    coral_fence();
    p->regs[HC_DB/4]=mask;
    coral_fence();
}
#if CORAL_UFS_LINK
#include "coral_ufs_link.h"
static void coral_link_store(struct coral_port *p,unsigned off,uint32_t value)
{
    coral_fence();
    p->regs[off/4]=value;
    coral_fence();
}
#endif
#endif

static int coral_ufs_status SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp,arg1,arg2)
    lck_mtx_lock(&coral_storage_lock);
    struct coral_ufs_report status=port.report;
    lck_mtx_unlock(&coral_storage_lock);
#if CORAL_DSU
    extern void coral_clock_snapshot(uint32_t out[3]);
    coral_clock_snapshot(status.mhz);
#endif
    return SYSCTL_OUT(req,&status,sizeof(status));
}
SYSCTL_DECL(_kern_hakios);
SYSCTL_PROC(_kern_hakios, OID_AUTO, coral_ufs, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL,0,coral_ufs_status,"S,coral_ufs_report","Coral read-only UFS result");

static int coral_close(__unused dev_t dev,__unused int flags,__unused int type,__unused struct proc *proc)
{
    return 0;
}

#if CORAL_DSU
#include "coral_dsu_disk.h"
#if CORAL_RADIO
#define primary coral_gpt_primary
#define partitions coral_gpt_partitions
#include "coral_units.h"
#undef primary
#undef partitions
// For drivers/radio: the modem's partitions by name. Up to 1 MiB in one turn, so
// that the system's own reads get between. A length of zero only asks the size.
int hakios_ufs_read_partition_exact(const char *name,uint64_t offset,uint8_t *dst,uint64_t len,uint64_t *bytes);
int hakios_ufs_read_partition_exact(const char *name,uint64_t offset,uint8_t *dst,uint64_t len,uint64_t *bytes)
{
    static struct coral_units units;
    static bool stopped;
    const int part=coral_part_index(name);
    uint32_t saved,rc=0;
    int err=0;
    if (part<0) return ENOENT;
    for (bool first=true;!err && (first || len);first=false) {
        lck_mtx_lock(&coral_storage_lock);
        if (!dsu_available || stopped || port.report.result) err=ENXIO;
        else if (!units.scanned || len) {
            if (!coral_acquire(&port,&saved)) err=EIO;
            else {
                if (!units.scanned) {
                    rc=coral_units_scan(&port,&units);
                    printf("CORAL MODEM PARTITIONS units %02x, code %x/%x, pages %u %u %u %u %u %u\n",units.seen,rc,units.refused,
                           units.part[0].blocks,units.part[1].blocks,units.part[2].blocks,units.part[3].blocks,
                           units.part[4].blocks,units.part[5].blocks);
                }
                for (unsigned i=0;i<16 && len && !rc;i++) {
                    uint32_t done;
                    rc=coral_unit_read(&port,&units,part,offset,dst,len>CORAL_UNIT_CHUNK ? CORAL_UNIT_CHUNK : (uint32_t)len,&done);
                    offset+=done;
                    dst+=done;
                    len-=done;
                }
                // Only a command that never ended makes the disk itself unsafe.
                if (rc==13) port.report.result=rc;
                stopped=rc!=0 && rc!=27;
                if (!coral_release(&port,saved) || rc) err=rc==27 ? EINVAL : EIO;
            }
        }
        if (!err && !units.part[part].blocks) err=ENOENT;
        if (!err && bytes) *bytes=(uint64_t)units.part[part].blocks*GPT_BLOCK;
        lck_mtx_unlock(&coral_storage_lock);
    }
    if (rc && rc!=27) printf("CORAL MODEM PARTITIONS stopped, code %x\n",rc);
    return err;
}
#endif
#else
static bool coral_reader(dev_t dev)
{
    return minor(dev)==0 && proc_selfpid()==1 && suser(kauth_cred_get(),NULL)==0;
}
static int coral_open(dev_t dev,int flags,__unused int type,__unused struct proc *proc)
{
    return !(flags&FWRITE) && (flags&FREAD) && coral_reader(dev) ? 0 : EPERM;
}
static int coral_write(__unused dev_t dev,__unused struct uio *uio,__unused int flags)
{
    return EROFS;
}
static int coral_read(dev_t dev,struct uio *uio,__unused int flags)
{
    if (!coral_reader(dev)) return EPERM;
    if (uio_offset(uio)!=0 || uio_resid(uio)!=CORAL_UFS_PAIR) return EINVAL;
    lck_mtx_lock(&coral_storage_lock);
    int err=EIO;
    if (coral_ufs_read(&port))
        err=uiomove((caddr_t)port.pair,sizeof(port.pair),uio);
    memset(port.pair,0,sizeof(port.pair));
    memset(port.backup,0,sizeof(port.backup));
    lck_mtx_unlock(&coral_storage_lock);
    return err;
}

static const struct cdevsw coral_storage_switch={
    .d_open=coral_open,.d_close=coral_close,.d_read=coral_read,.d_write=coral_write,
    .d_ioctl=eno_ioctl,.d_stop=eno_stop,.d_reset=eno_reset,.d_select=eno_select,
    .d_mmap=eno_mmap,.d_strategy=eno_strat,.d_type=0
};

#endif

void coral_ufs_init(void)
{
    const struct hakios_board *b=hakios_board();
    uint32_t address=0;
    uint64_t frequency;
    __asm__ volatile("mrs %0,cntfrq_el0" : "=r"(frequency));
    if (!b || strcmp(b->name,"coral") || strcmp(b->soc,"sm8150") || frequency!=19200000 ||
        !PE_parse_boot_argn("coral_ufs_dma",&address,sizeof(address)) ||
        address<0x80000000u || address>0x84500000u-CORAL_POOL || (address&16383)) return;

    // A region inside the loader's BSS below the XNU aperture, never a
    // physical address supplied by userspace or a firmware queue page.
    port.physical=address;
#if CORAL_DSU
    // Metadata and read data live in ordinary RAM. Map this private pool
    // exactly once as Normal NC. The UFS controller remains Device memory.
    _Static_assert(CORAL_POOL==132u*16384,"exact mapping size");
    uint32_t span=0;
    if (!PE_parse_boot_argn("coral_qpool",&span,sizeof(span)) || span!=CORAL_POOL) return;
    if (hakios_normal_nc_lo || hakios_normal_nc_hi || PAGE_SIZE!=16384) return;
    hakios_normal_nc_lo=address;
    hakios_normal_nc_hi=address+CORAL_POOL;
    port.dma=(volatile uint32_t *)ml_io_map_wcomb(address,CORAL_POOL);
#else
    port.dma=(volatile uint32_t *)ml_io_map(address,CORAL_POOL);
#endif
    port.regs=(volatile uint32_t *)ml_io_map(0x01d84000,0x2500);
    if (!port.dma || !port.regs) return;
#if CORAL_DSU
    dsu_register();
    dsu_publish();
#else
    int major=cdevsw_add(-1,&coral_storage_switch);
    if (major>=0)
        (void)devfs_make_node(makedev(major,0),DEVFS_CHAR,UID_ROOT,GID_WHEEL,0400,"rcoral-gpt");
#endif
}
#else
void coral_ufs_init(void) {}
#endif
