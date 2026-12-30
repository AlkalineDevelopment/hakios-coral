// SPDX-License-Identifier: APSL-2.0
// The kernel side of the Pixel's Adreno 640. It takes the place of HakiOS
// adreno.c and exports the same hakios_gpu_* functions to BoardGPU.cpp. A
// build without CORAL_GPU compiles the original file unchanged.
#include "coral_ufs_profile.h"
void coral_gpu_init(void);

#if CORAL_GPU
#include <arm/pmap_public.h>
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <mach/vm_param.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <sys/board/input.h>
#include <sys/errno.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include <vm/pmap.h>
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>
#include "board.h"
#include "cache.h"
#include "kernel.h"
#include "scm.h"
#define HAKIOS_MMIO_EXACT
#include "mmio.h"
#include "coral_gpu_core.h"
#include "coral_gpu_policy.h"
#include "coral_ram.h"
#include "coral_gpu_image.h"
#include "coral_gpu_view.h"
#include "coral_quiet.h"

extern pmap_paddr_t hakios_normal_nc_lo,hakios_normal_nc_hi;
extern vm_offset_t ml_io_map_unmappable(vm_offset_t,vm_size_t,unsigned);
extern void ml_io_unmap(vm_offset_t,vm_size_t);
extern void HakiosGPUStart(void);
extern void HakiosGPUStop(void);
extern bool board_gpu_tick(bool (*tick)(void));
extern bool MiniIOMobileFramebufferMetal(bool named);
extern void coral_gpu_paint(void);
extern uint64_t coral_frame_at;                  // Milliseconds, the last frame of the window server
extern uint64_t coral_touch_ms;                  // And the last touch
extern void coral_ram_gpu(unsigned level,unsigned bin);
unsigned coral_gpu_busy;                         // Percent of the last tick

// The four TrustZone calls and the thermal ones share one session at a time.
static LCK_GRP_DECLARE(coral_gpu_group,"coral-gpu");
static LCK_MTX_DECLARE(coral_secure_mutex,&coral_gpu_group);
void coral_secure_lock(void);
void coral_secure_unlock(void);
void coral_secure_lock(void) { lck_mtx_lock(&coral_secure_mutex); }
void coral_secure_unlock(void) { lck_mtx_unlock(&coral_secure_mutex); }

static struct coral_gpu core;
static struct coral_gpu_space space;
static struct coral_gpu_heat heat;
static struct coral_gpu_split split;
static unsigned outer=CORAL_GPU_TOP;      // The skin rules' ceiling
static uint64_t outer_at;
static struct coral_gpu_load load;
static struct coral_gpu_deaths deaths;
static uint64_t heat_at,moved_at;       // Absolute times of the last sample and the last progress
static uint32_t moved;
static unsigned recoveries;
static bool ready,named,deaf;
static struct coral_gpu_view view;
enum { CORAL_GPU_RECOVERIES=8, CORAL_GPU_HUNG_MS=4000, CORAL_GPU_HEAT_WAIT_MS=8000 };

// ---- registers -----------------------------------------------------------

// Only what the driver uses. The GMU window stops before the clock block.
static struct { uint32_t base,bytes; vm_offset_t va; } window[]={
    {0x02c00000,0x40000,0},{CORAL_GPU_GMU,0x26000,0},{CORAL_GPU_CC,0x9000,0},{CORAL_GPU_SMMU,0x10000,0},
    {0x0b290000,0x8000,0},{0x0b490000,0x4000,0},{0x00170000,0x4000,0},{0x00784000,0x4000,0},{KEEP,KEEP_BYTES,0},
};

static vm_offset_t place(uint32_t address)
{
    for (unsigned i=0;i<sizeof(window)/sizeof(*window);i++)
        if (address-window[i].base<window[i].bytes) return window[i].va+(address-window[i].base);
    panic("coral-gpu: register %#x is outside every window",address);
}
static uint32_t core_read(uint32_t address)
{
    uint32_t v=rd(place(address));
    __asm__ volatile("dmb oshld" ::: "memory");
    return v;
}
static void core_write(uint32_t address,uint32_t value)
{
    __asm__ volatile("dsb sy" ::: "memory");
    wr(place(address),value);
    __asm__ volatile("dsb sy" ::: "memory");
}
static void core_pause(unsigned us)
{
    if (us<1000) delay(us);
    else delay_for_interval(us,NSEC_PER_USEC);
}
static int core_secure(uint32_t call,uint32_t arguments,uint64_t a,uint64_t b,uint64_t c,uint64_t *answer)
{
    *answer=0;
    hakios_barrier();
    coral_secure_lock();
    int rc=hakios_scm_call(SCM_64|SCM_SIP|call,arguments,a,b,c,answer);
    coral_secure_unlock();
    return rc;
}

static uint64_t now_ms(void)
{
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
    return ns/NSEC_PER_MSEC;
}

// The number goes to the panel before the step runs, so a frozen picture
// names it. The live view repeats the same line.
static void core_step(unsigned step)
{
    // A recovery repeats a few steps long after the start. It has a limit of
    // its own and is not a start that got stuck.
    if (hakios_gpu_ready() && step<CORAL_STEP_REACH) return;
    __atomic_store_n(&view.step_at,now_ms(),__ATOMIC_RELAXED);
    __atomic_store_n(&view.step,step,__ATOMIC_RELEASE);
    printf("CORAL GPU %u %s\n",step,coral_gpu_step_name(step));
    coral_gpu_paint();
}
static const struct coral_gpu_io core_io={
    .read=core_read,.write=core_write,.pause=core_pause,.step=core_step,.secure=core_secure
};

static uint32_t physical_read(uintptr_t base,unsigned off) { return core_read((uint32_t)base+off); }
static uint32_t mapped_read(uintptr_t base,unsigned off)
{
    uint32_t v=rd(base+off);
    __asm__ volatile("dmb oshld" ::: "memory");
    return v;
}
static void space_clean(const volatile void *start,uint64_t bytes)
{
    hakios_cache_clean((uintptr_t)start,(uintptr_t)start+bytes);
}

// The lower of the die's and the skin's. Zero before the first sample.
static unsigned gpu_ceiling(void)
{
    unsigned die=__atomic_load_n(&heat.ceiling,__ATOMIC_RELAXED),skin=__atomic_load_n(&outer,__ATOMIC_RELAXED);
    if (die>CORAL_GPU_TOP) die=0;
    return die<skin ? die : skin;
}

void coral_gpu_view_copy(struct coral_gpu_view *out);
void coral_gpu_view_copy(struct coral_gpu_view *out)
{
    out->step=__atomic_load_n(&view.step,__ATOMIC_ACQUIRE);
    out->step_at=__atomic_load_n(&view.step_at,__ATOMIC_RELAXED);
    out->failed=__atomic_load_n(&view.failed,__ATOMIC_ACQUIRE);
    out->detail=__atomic_load_n(&view.detail,__ATOMIC_RELAXED);
    out->withdrawn_at=__atomic_load_n(&view.withdrawn_at,__ATOMIC_ACQUIRE);
    out->mhz=(coral_gpu_row[core.level<CORAL_GPU_ROWS ? core.level : 0].khz+500)/1000;
    out->ceiling=(coral_gpu_row[gpu_ceiling()].khz+500)/1000;
    out->resets=core.resets;
    out->deaths=deaths.count;
    out->named=__atomic_load_n(&named,__ATOMIC_ACQUIRE);
    out->ready=__atomic_load_n(&ready,__ATOMIC_ACQUIRE);
    out->held=heat.hold;
    out->now=now_ms();
}

// ---- heat ----------------------------------------------------------------

// From the 10 ms governor, both GPU sensors. One writer.
void coral_gpu_heat_input(bool valid,int hottest);
void coral_gpu_heat_input(bool valid,int hottest)
{
    coral_gpu_heat_sample(&heat,CORAL_GPU_TOP,valid,hottest);
    __atomic_store_n(&heat_at,now_ms(),__ATOMIC_RELEASE);
}
// From the same worker. Skin in thousandths of a degree, the dies in tenths.
void coral_gpu_skin_input(bool valid,unsigned flags,int skin,int gpu,int cpu);
void coral_gpu_skin_input(bool valid,unsigned flags,int skin,int gpu,int cpu)
{
    uint64_t at=now_ms();
    unsigned level=coral_gpu_skin_level(valid,flags,CORAL_GPU_TOP);
    if (valid && (!outer_at || at-outer_at>=CORAL_GPU_SKIN_MS)) {
        outer_at=at;
        (void)coral_gpu_split_sample(&split,CORAL_GPU_TOP,skin,gpu,cpu);
    }
    if (split.level && split.level<level) level=split.level;
    __atomic_store_n(&outer,level,__ATOMIC_RELEASE);
}
static bool heat_fresh(void)
{
    uint64_t at=__atomic_load_n(&heat_at,__ATOMIC_ACQUIRE);
    return at && now_ms()-at<CORAL_GPU_STALE_MS;
}
// True while no new work may start. A clock that no longer obeys counts too.
bool coral_gpu_held(void);
bool coral_gpu_held(void)
{
    return heat.hold || (deaf && core.level>heat.ceiling);
}

// ---- the functions of adreno.c -------------------------------------------

uint32_t gpu_log;
uint32_t gpu_va=2;              // Addresses described and a gap after every buffer
uint32_t hakios_gpu_fair_ms=30;
uint32_t hakios_gpu_kept_seconds=10;
extern int hakios_gpu_memory_report(char *out,size_t room);
SYSCTL_DECL(_kern_hakios);
SYSCTL_UINT(_kern_hakios,OID_AUTO,gpu_fair_ms,CTLFLAG_RW|CTLFLAG_LOCKED,&hakios_gpu_fair_ms,0,
    "every program but the window server waits for its last GPU submission, at most this many ms");
SYSCTL_UINT(_kern_hakios,OID_AUTO,gpu_kept_seconds,CTLFLAG_RW|CTLFLAG_LOCKED,&hakios_gpu_kept_seconds,0,
    "a GPU buffer kept for its program is let go this many seconds after it was given back");

static int gpu_memory_text SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp,arg1,arg2)
    const size_t room=16384;
    char *text=kalloc_data(room,Z_WAITOK|Z_ZERO);
    if (!text) return ENOMEM;
    int n=hakios_gpu_memory_report(text,room);
    int error=SYSCTL_OUT(req,text,(size_t)n+1);
    kfree_data(text,room);
    return error;
}
SYSCTL_PROC(_kern_hakios,OID_AUTO,gpu_memory,CTLTYPE_STRING|CTLFLAG_RD|CTLFLAG_LOCKED,NULL,0,gpu_memory_text,"A",
    "what each program holds of the GPU");
static int gpu_state_read_out SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp,arg1,arg2)
    struct coral_gpu_view v={0};
    coral_gpu_view_copy(&v);
    return SYSCTL_OUT(req,&v,sizeof(v));
}
SYSCTL_PROC(_kern_hakios,OID_AUTO,coral_gpu,CTLTYPE_OPAQUE|CTLFLAG_RD|CTLFLAG_LOCKED,NULL,0,gpu_state_read_out,
    "S,coral_gpu_view","Coral GPU bring-up and speed");

bool hakios_gpu_ready(void) { return __atomic_load_n(&ready,__ATOMIC_ACQUIRE); }

bool hakios_gpu_parameter(uint32_t which,uint64_t *value)
{
    switch (which) {        // MSM_PARAM_*
    case 0x01: *value=640; return true;                         // GPU_ID
    case 0x02: case 0x06: *value=0x100000; return true;         // GMEM size and base
    case 0x03: *value=CORAL_GPU_CHIPID|(uint64_t)coral_gpu_bin(core.state.fuse)<<32; return true;
    case 0x04: *value=coral_gpu_row[CORAL_GPU_TOP].khz*1000ull; return true;
    case 0x05: *value=mach_absolute_time(); return true;
    case 0x07: *value=1; return true;                           // Priorities
    case 0x08: case 0x0a: case 0x11: case 0x13: *value=0; return true;
    case 0x09: *value=__atomic_load_n(&core.resets,__ATOMIC_ACQUIRE); return true;
    case 0x0e: *value=CORAL_GPU_VA; return true;
    case 0x0f: *value=CORAL_GPU_VA_BYTES; return true;
    case 0x10: *value=15; return true;                          // Highest bank bit
    case 0x12: *value=6; return true;                           // UBWC swizzle
    default: return false;
    }
}

uint64_t hakios_gpu_address(uint64_t size) { return coral_space_take(&space,size); }
void hakios_gpu_address_free(uint64_t address,uint64_t size)
{
    if (!coral_space_give(&space,address,size))
        printf("CORAL GPU addresses %#llx +%#llx are not in use\n",address,size);
}
void hakios_gpu_space(uint64_t *used,uint32_t *live,uint64_t *largest,unsigned *holes,unsigned *most,
                      uint64_t *lost,uint32_t *refused)
{
    *used=space.used;
    *live=space.live;
    *largest=coral_space_largest(&space);
    *holes=space.holes;
    *most=space.most;
    *lost=space.lost;
    *refused=space.refused;
}
bool hakios_gpu_map(uint64_t address,uint64_t phys,bool read_only)
{
    return coral_space_map(&space,address,phys,read_only);
}
void hakios_gpu_mapped(void) { coral_space_commit(&space); }

// ---- done ----------------------------------------------------------------
// The GPU rings when it has written a fence. Whoever waited for a frame asked for it
// every 50 to 200 us before, two threads at a time, some seventy times a frame. The core
// stays powered as long as `ready` holds, so its registers may be read here.
extern kern_return_t gic_v3_spi_attach(uint32_t,bool,void (*)(void *,uint32_t),void *);
extern void gic_v3_spi_mask(uint32_t);
extern void gic_v3_spi_unmask(uint32_t);
enum { GPU_INTID=32+300, GPU_FALSE_RINGS=1000, GPU_REST_MS=2 };
static bool rings;
static uint32_t rang;
static void gpu_rang(__unused void *context,uint32_t intid)
{
    static unsigned empty;
    if (!__atomic_load_n(&ready,__ATOMIC_ACQUIRE)) { gic_v3_spi_mask(intid); return; }
    uint32_t what=core_read(GPU_REG(RBBM_INT))&RBBM_DONE;
    if (what) {
        core_write(GPU_REG(RBBM_CLEAR),what);
        (void)core_read(GPU_REG(RBBM_INT));     // The line is down before the interrupt is over
        empty=0;
    } else if (++empty>=GPU_FALSE_RINGS) {
        // Not ours, and it does not stop: back to asking.
        gic_v3_spi_mask(intid);
        __atomic_store_n(&rings,false,__ATOMIC_RELEASE);
    }
    __atomic_fetch_add(&rang,1,__ATOMIC_RELEASE);
    thread_wakeup((event_t)&rang);
}
// Until the GPU rings, or two milliseconds for a ring that is lost. False: it does not ring.
bool coral_gpu_rest(uint32_t fence);
bool coral_gpu_rest(uint32_t fence)
{
    if (!__atomic_load_n(&rings,__ATOMIC_ACQUIRE)) return false;
    assert_wait_timeout((event_t)&rang,THREAD_UNINT,GPU_REST_MS,NSEC_PER_MSEC);
    if (!hakios_gpu_ready() || gpu_passed(&core,fence)) clear_wait(current_thread(),THREAD_AWAKENED);
    else thread_block(THREAD_CONTINUE_NULL);
    return true;
}

static void dead(const char *why);
bool hakios_gpu_unmap(uint64_t address,uint64_t size)
{
    for (uint64_t o=0;o<size;o+=4096) (void)coral_space_set(&space,address+o,0);
    coral_space_commit(&space);
    // The stream no longer matches once the driver has stopped.
    if (!hakios_gpu_ready()) return true;
    if (gpu_forget(&core,GPU_BANK)) return true;
    dead("the SMMU did not finish an invalidation");
    return false;
}

void hakios_gpu_to_memory(void *start,uint64_t size)
{
    if (start && size) hakios_cache_flush((uintptr_t)start,(uintptr_t)start+size);
    else hakios_barrier();
}

// Progress is a new number in the fence word. An idle core always moves.
static void watch(void)
{
    uint32_t done=gpu_done(&core);
    if (done!=moved || done==core.fence) {
        moved=done;
        moved_at=now_ms();
    }
}
bool hakios_gpu_done(uint32_t fence)
{
    watch();
    return gpu_passed(&core,fence);
}
uint32_t hakios_gpu_last(void) { return core.fence; }
uint32_t coral_gpu_working(void);
uint32_t coral_gpu_working(void) { return core.fence && !gpu_passed(&core,core.fence); }

// Work is queued and nothing has finished for long. A shorter wait that ran
// out is only a slow frame at a low clock.
bool coral_gpu_hung(void);
bool coral_gpu_hung(void)
{
    watch();
    return hakios_gpu_ready() && now_ms()-moved_at>=CORAL_GPU_HUNG_MS;
}

void hakios_gpu_worked(uint64_t *microseconds,uint32_t *submissions,uint32_t by[7])
{
    gpu_times(&core);
    *microseconds=core.ticks*10/192;
    *submissions=core.ran;
    memcpy(by,core.ran_by,sizeof(core.ran_by));
    memset(core.ran_by,0,sizeof(core.ran_by));
    core.ticks=0;
    core.ran=0;
}

// Who wants to know what each submission took, under the same lock
void coral_gpu_note(void (*note)(uint32_t fence,uint64_t ticks));
void coral_gpu_note(void (*note)(uint32_t fence,uint64_t ticks)) { core.note=note; }
// The clock and the most the heat allows now, in MHz
void coral_gpu_clock(uint32_t mhz[2]);
void coral_gpu_clock(uint32_t mhz[2])
{
    unsigned most=heat_fresh() ? gpu_ceiling() : 1;
    mhz[0]=coral_gpu_row[core.level<CORAL_GPU_ROWS ? core.level : 0].khz/1000;
    mhz[1]=coral_gpu_row[most<CORAL_GPU_ROWS ? most : 0].khz/1000;
}

// Called with the clients' lock held. A full ring drains while the core
// works, so wait for room as long as something still finishes.
uint32_t hakios_gpu_submit(const uint64_t *addresses,const uint32_t *words,uint32_t count)
{
    if (!count || count>RING_WORDS/8 || !hakios_gpu_ready()) return 0;
    gpu_times(&core);
    while (gpu_gx_on(&core) && gpu_ring_free(&core)<gpu_words_needed(count)) {
        if (coral_gpu_hung()) return 0;
        core_pause(1000);
        gpu_times(&core);
    }
    watch();
    return gpu_submit(&core,addresses,words,count);
}

void hakios_gpu_ib(uint64_t ib[2])
{
    ib[0]=ib[1]=0;
    if (!gpu_gx_on(&core)) return;
    static const uint16_t at[2][2]={{CP_IB1,CP_IB1_LEFT},{CP_IB2,CP_IB2_LEFT}};
    for (unsigned i=0;i<2;i++)
        if (core_read(GPU_REG(at[i][1])))
            ib[i]=(uint64_t)core_read(GPU_REG(at[i][0]+1))<<32|core_read(GPU_REG(at[i][0]));
}

static void fault_line(void)
{
    uint32_t b=BANK_REG(GPU_BANK),fsr=core_read(b+BANK_FSR);
    if (!(fsr&FSR_FAULTS)) return;
    static unsigned said;
    if (said++<32)
        printf("CORAL GPU fault %#x at %#llx syndrome %#x, last submission %u, done %u\n",fsr,
            (uint64_t)core_read(b+BANK_FAR+4)<<32|core_read(b+BANK_FAR),core_read(b+BANK_SYNDROME),
            core.fence,gpu_done(&core));
    core_write(b+BANK_FSR,fsr);
}

void hakios_gpu_report(const char *why)
{
    if (!hakios_gpu_ready()) {
        printf("CORAL GPU %s: already stopped\n",why);
        return;
    }
    printf("CORAL GPU %s: last %u done %u level %u gx %#x gmu fault %#x\n",why,core.fence,gpu_done(&core),
        core.level,core_read(CC_REG(0x100c)),gpu_faults(&core,GMU_BANK));
    if (gpu_gx_on(&core))
        printf("CORAL GPU ring %u of %u status %#x int %#x fault %#x cp %#x protect %#x\n",
            core_read(GPU_REG(CP_READ)),core.at,core_read(GPU_REG(RBBM_STATUS)),core_read(GPU_REG(RBBM_INT)),
            core_read(GPU_REG(CP_FAULT)),core_read(GPU_REG(CP_INT)),core_read(GPU_REG(CP_PROTECT)));
    fault_line();
}

#if !CORAL_METAL_FALLBACK
extern void coral_metal_lost(const char *why);       // coral_startup.h: the report, then a restart
#endif
static void withdraw(const char *why)
{
    if (!__atomic_exchange_n(&named,false,__ATOMIC_ACQ_REL)) return;
    (void)MiniIOMobileFramebufferMetal(false);
    __atomic_store_n(&view.withdrawn_at,now_ms(),__ATOMIC_RELEASE);
    printf("CORAL METAL WITHDRAWN: %s\n",why);
#if !CORAL_METAL_FALLBACK
    // Nobody should take a phone that draws in software for one with Metal.
    coral_metal_lost(why);
#endif
}

// No way back in this boot. Memory first: the stream is cut before any page
// a client gives back can go to somebody else.
static void dead(const char *why)
{
    if (!__atomic_exchange_n(&ready,false,__ATOMIC_ACQ_REL)) return;
    printf("CORAL GPU STOPPED: %s, step %u detail %#x\n",why,core.failed,core.detail);
    coral_gpu_park(&core);
    if (!coral_gpu_parked(&core)) panic("coral-gpu: the GPU keeps its memory after a stop");
    withdraw(why);
    thread_wakeup((event_t)&rang);
}

bool hakios_gpu_recover(void)
{
    if (!hakios_gpu_ready()) return false;
    if (recoveries>=CORAL_GPU_RECOVERIES) {
        dead("too many hangs");
        return false;
    }
    ++recoveries;
    if (rings) gic_v3_spi_mask(GPU_INTID);
    bool ok=coral_gpu_recover(&core);
    if (rings && ok) gic_v3_spi_unmask(GPU_INTID);
    printf("CORAL GPU RECOVERY %u %s, submissions up to %u given up\n",recoveries,ok ? "done" : "failed",core.fence);
    if (!ok) dead("recovery failed");
    moved=gpu_done(&core);
    moved_at=now_ms();
    return ok;
}

void hakios_gpu_stop(void) { dead("the system is stopping"); }
void hakios_adreno_stop(void) { if (hakios_gpu_ready()) HakiosGPUStop(); }
// Panic path, one processor, no locks and no sleep. A reset follows.
void hakios_adreno_quiesce(void)
{
    if (!__atomic_exchange_n(&ready,false,__ATOMIC_ACQ_REL)) return;
    core_write(SMR_REG(GPU_STREAM),0);
}
void hakios_adreno_minute(void) {}
uint32_t hakios_adreno_core_mhz(void);
uint32_t hakios_adreno_core_mhz(void) { return hakios_gpu_ready() ? coral_gpu_row[core.level].khz/1000 : 0; }
void hakios_adreno_init(void) {}

// The board description has no scanout layout, so adreno.c answers no too.
bool hakios_display_scan_start(void);
bool hakios_display_scan(uint32_t *frame,uint32_t *line);
bool hakios_display_scan_video(void);
void hakios_mmio_watch(const char *name,uint32_t phys);
bool hakios_display_scan_start(void) { return false; }
bool hakios_display_scan(__unused uint32_t *frame,__unused uint32_t *line) { return false; }
bool hakios_display_scan_video(void) { return false; }
void hakios_mmio_watch(__unused const char *name,__unused uint32_t phys) {}

// ---- speed ---------------------------------------------------------------

// Every 50 ms under the clients' lock. False ends the thread.
static bool speed_tick(void)
{
    static uint64_t last;
    static uint32_t khz[CORAL_GPU_ROWS],done_before;
    static uint64_t worked_at;
    if (!hakios_gpu_ready()) return false;
    uint64_t at=now_ms();
    if (!last) {
        for (unsigned i=0;i<CORAL_GPU_ROWS;i++) khz[i]=coral_gpu_row[i].khz;
        last=at;
        return true;
    }
    uint64_t span=(at-last)*19200;
    if (!span) return true;
    last=at;
    gpu_times(&core);
    unsigned busy=(unsigned)(core.busy>=span ? 100 : core.busy*100/span);
    core.busy=0;
    watch();
    bool stuck=at-moved_at>=CORAL_GPU_LONG_MS;          // One long job, not timed yet
    if (stuck) busy=100;
    unsigned ceiling=heat_fresh() ? gpu_ceiling() : 1;
    if (!ceiling) ceiling=1;
    unsigned want=coral_gpu_pick(&load,khz,core.level,ceiling,busy);
    bool lively=coral_ram_lively(at,__atomic_load_n(&coral_frame_at,__ATOMIC_RELAXED),
                                 __atomic_load_n(&coral_touch_ms,__ATOMIC_RELAXED));
    unsigned floor=stuck ? ceiling : lively ? CORAL_GPU_MOVING : 1;
    if (floor>ceiling) floor=ceiling;
    if (want<floor) want=floor;
    if (want!=core.level && !deaf) {
        uint32_t error=gpu_set_level(&core,want);
        if (error) {
            // Do not ask again. The held state covers a level that is too high.
            deaf=true;
            printf("CORAL GPU speed request refused %#x, staying at level %u\n",error,core.level);
        }
    }
    // What this speed needs of the RAM, while the core has work.
    if (busy || done_before!=gpu_done(&core)) worked_at=at;
    done_before=gpu_done(&core);
    coral_ram_gpu(worked_at && at-worked_at<CORAL_GPU_MOVING_MS ? core.level : 0,coral_gpu_bin(core.state.fuse));
    __atomic_store_n(&coral_gpu_busy,busy,__ATOMIC_RELAXED);
    fault_line();
    return true;
}
static void speed_thread(__unused void *arg,__unused wait_result_t result)
{
    coral_quiet("coral: GPU speed");
    while (board_gpu_tick(speed_tick)) {
        uint64_t deadline;
        clock_interval_to_deadline(CORAL_GPU_TICK_MS,NSEC_PER_MSEC,&deadline);
        (void)assert_wait_deadline((event_t)&load,THREAD_UNINT,deadline);
        thread_block(THREAD_CONTINUE_NULL);
    }
    thread_terminate(current_thread());
}

// ---- the way back --------------------------------------------------------

// From the exit path of the process, before its parent can restart it.
void coral_gpu_exit(const char *name);
void coral_gpu_exit(const char *name)
{
    if (!__atomic_load_n(&named,__ATOMIC_ACQUIRE) || strcmp(name,"backboardd")) return;
    if (coral_gpu_death(&deaths,(unsigned)(now_ms()/1000))) withdraw("backboardd died twice");
    else printf("CORAL METAL backboardd exit %u\n",deaths.count);
}

// ---- start ---------------------------------------------------------------

static bool fail(uint32_t detail)
{
    (void)gpu_fail(&core,detail);
    return false;
}

static bool map_registers(void)
{
    for (unsigned i=0;i<sizeof(window)/sizeof(*window);i++)
        if (!(window[i].va=ml_io_map(window[i].base,window[i].bytes))) return fail(i);
    return true;
}

// ABL's locator, then the database inside the reserved range the loader has
// already compared with the tree.
static bool map_database(void)
{
    vm_offset_t locator=ml_io_map(0x0c3f000c,8);
    if (!locator) return fail(0x100);
    uint32_t at=mapped_read(locator,0),bytes=mapped_read(locator,4);
    if (!coral_db_range(at,bytes)) return fail(at);
    core.database=ml_io_map(at,bytes);
    core.database_bytes=bytes;
    core.database_read=mapped_read;
    return core.database ? true : fail(0x101);
}

static bool map_memory(void)
{
    if (PAGE_SIZE!=16384 || hakios_normal_nc_lo || hakios_normal_nc_hi) return fail(0x200);
    // One mapping, Normal non-cacheable. The window is only consulted while
    // the entries are made and belongs to the disk driver afterwards.
    hakios_normal_nc_lo=coral_gpu_private.start;
    hakios_normal_nc_hi=coral_gpu_private.start+PRIV_META;
    core.mem=(volatile uint8_t *)ml_io_map_wcomb(coral_gpu_private.start,PRIV_META);
    hakios_normal_nc_lo=hakios_normal_nc_hi=0;
    core.physical=coral_gpu_private.start;
    return core.mem ? true : fail(0x201);
}

// 4 MiB of tables in the kernel's own memory, written through the cache and
// cleaned. The SMMU only ever reads them.
static bool map_tables(void)
{
    vm_offset_t va=0;
    const vm_size_t bytes=4096ul*CORAL_GPU_TABLES;
    if (kmem_alloc_contig(kernel_map,&va,bytes,PAGE_MASK,0,0,KMA_DATA|KMA_ZERO|KMA_PERMANENT,
                          VM_KERN_MEMORY_IOKIT)!=KERN_SUCCESS) return fail(0x300);
    core.tables=kvtophys(va);
    if (!core.tables || kvtophys(va+bytes-PAGE_SIZE)!=core.tables+bytes-PAGE_SIZE ||
        core.tables+bytes>CORAL_GPU_PA_LIMIT) return fail(0x301);
    hakios_cache_flush(va,va+bytes);
    coral_space_init(&space,(volatile uint64_t *)va,core.tables,space_clean);
    return true;
}

// Client buffers are XNU's pages. Write one below and one anywhere through
// the same calls a client uses, then take them away again.
static bool reach(void)
{
    gpu_begin(&core,CORAL_STEP_REACH);
    for (unsigned i=0;i<2;i++) {
        vm_offset_t va=0;
        if (kmem_alloc_contig(kernel_map,&va,PAGE_SIZE,PAGE_MASK,i ? 0 : (ppnum_t)atop(0xffffffff),0,
                              KMA_DATA|KMA_ZERO,VM_KERN_MEMORY_IOKIT)!=KERN_SUCCESS) return fail(0x400+i);
        volatile uint32_t *p=(volatile uint32_t *)va;
        uint64_t phys=kvtophys(va),at=hakios_gpu_address(PAGE_SIZE);
        unsigned last=PAGE_SIZE/4-1,n=0;
        if (!at) return fail(0x410+i);
        for (unsigned o=0;o<PAGE_SIZE;o+=4096)
            if (!hakios_gpu_map(at+o,phys+o,false)) return fail(0x420+i);
        hakios_gpu_mapped();
        n+=gpu_store(p+n,at+4096,0xc0a20000+i);
        n+=gpu_store(p+n,at+4*last,0xc0a30000+i);
        hakios_cache_flush(va,va+PAGE_SIZE);
        uint32_t fence=hakios_gpu_submit(&at,&n,1);
        bool done=fence && gpu_finish(&core,fence,500000);
        hakios_cache_flush(va,va+PAGE_SIZE);
        if (!done || p[1024]!=0xc0a20000+i || p[last]!=0xc0a30000+i) {
            uint32_t fault=gpu_faults(&core,GPU_BANK);
            return fail(fault ? 0x10000|fault : p[1024]);
        }
        printf("CORAL GPU wrote %#llx and %#llx\n",phys+4096,phys+4*last);
        if (!hakios_gpu_unmap(at,PAGE_SIZE)) return fail(0x430+i);
        hakios_gpu_address_free(at,PAGE_SIZE);
        kmem_free(kernel_map,va,PAGE_SIZE);
    }
    return !gpu_faults(&core,GPU_BANK) || fail(0x440);
}

static bool start(void)
{
    uint32_t tree=0;
    core.io=&core_io;
    core.image=&coral_gpu_files;
    gpu_begin(&core,CORAL_STEP_TREE);
    // 0x1000 and the mask of differences, only from the physical loader.
    if (!PE_parse_boot_argn("coral_gpu",&tree,sizeof(tree)) || tree!=0x1000) return fail(tree);
    // The governor owns the GPU sensors and has finished its own TrustZone
    // setup by the time it publishes a sample.
    gpu_begin(&core,CORAL_STEP_HEAT);
    for (unsigned waited=0;!heat_fresh() || heat.hold;waited+=20) {
        if (waited>=CORAL_GPU_HEAT_WAIT_MS) return fail(heat.hold);
        delay_for_interval(20,NSEC_PER_MSEC);
    }
    gpu_begin(&core,CORAL_STEP_MEMORY);
    if (!map_memory() || !gpu_memory(&core,PRIV_META) || !map_tables() || !map_registers() ||
        !map_database()) return false;
    const vm_size_t zap=round_page(CORAL_GPU_ZAP+CORAL_GPU_ZAP_BYTES)-trunc_page(CORAL_GPU_ZAP);
    core.meta=(volatile uint32_t *)ml_io_map_unmappable(coral_gpu_private.start+PRIV_META,PRIV_META_BYTES,VM_WIMG_IO);
    vm_offset_t region=ml_io_map_unmappable(trunc_page(CORAL_GPU_ZAP),zap,VM_WIMG_IO);
    if (!core.meta || !region) return fail(0x500);
    core.zap=(volatile uint32_t *)(region+(CORAL_GPU_ZAP&PAGE_MASK));
    // Before the first buffer has a page
    core.kept=gpu_keep(&core,KEEP_SLICE,2560);
    core.walks_kept=core.kept && gpu_keep(&core,KEEP_WALKS,512);
    space.attribute=core.kept ? CORAL_PTE_KEPT : 0;
    printf("CORAL GPU system cache %s, for page walks %s; slices on:",core.kept ? "on" : "NOT TO BE HAD",core.walks_kept ? "too" : "not");
    for (unsigned n=0;n<32;n++) if (core_read(KEEP+n*0x1000+4)&1) printf(" %u (%u KiB)",n,(core_read(KEEP+0x21004+8*n)>>16)/4);
    printf("\n");
    bool up=coral_gpu_bring_up(&core,physical_read);
    // TrustZone owns the region now. Leave no mapping of it behind.
    ml_io_unmap(region,zap);
    ml_io_unmap((vm_offset_t)core.meta,PRIV_META_BYTES);
    core.zap=core.meta=NULL;
    printf("CORAL GPU fuse %#x rails",core.state.fuse);
    for (unsigned i=0;i<CORAL_GPU_RAILS;i++) {
        const struct coral_gpu_levels *r=&core.rail[i];
        printf(" %#x/%u/%u",r->address,r->count,r->count ? r->level[r->count-1] : 0);
    }
    printf("\n");
    if (!up) return false;
    moved=gpu_done(&core);
    moved_at=now_ms();
    __atomic_store_n(&ready,true,__ATOMIC_RELEASE);
    core_write(GPU_REG(RBBM_CLEAR),RBBM_DONE);
    rings=gic_v3_spi_attach(GPU_INTID,false,gpu_rang,NULL)==KERN_SUCCESS;
    printf("CORAL GPU %s\n",rings ? "rings when it is done" : "has NO INTERRUPT, it is asked");
    return reach();
}

void coral_gpu_init(void)
{
    const struct hakios_board *b=hakios_board();
    if (!b || strcmp(b->name,"coral") || strcmp(b->soc,"sm8150")) return;
    if (!start()) {
        __atomic_store_n(&ready,false,__ATOMIC_RELEASE);
        coral_gpu_park(&core);
        __atomic_store_n(&view.detail,core.detail,__ATOMIC_RELAXED);
        __atomic_store_n(&view.failed,core.failed ? core.failed : core.step,__ATOMIC_RELEASE);
        printf("CORAL GPU OFF at step %u %s, detail %#x. Software renderer.\n",core.failed,
            coral_gpu_step_name(core.failed),core.detail);
        coral_gpu_paint();
        return;
    }
    core_step(CORAL_STEP_SERVICE);
    HakiosGPUStart();
    thread_t thread;
    if (kernel_thread_start(speed_thread,NULL,&thread)==KERN_SUCCESS) thread_deallocate(thread);
    else printf("CORAL GPU speed thread failed, 257 MHz only\n");
    // Before launchd exists, so every program sees the same answer.
    bool ok=MiniIOMobileFramebufferMetal(true);
    __atomic_store_n(&named,ok,__ATOMIC_RELEASE);
    core_step(CORAL_STEP_READY);
    printf("CORAL GPU READY bin %u smmu %#x/%#x metal %s\n",coral_gpu_bin(core.state.fuse),core.state.idr0,
        core.state.idr1,ok ? "named" : "NOT NAMED");
}
#else
#include "adreno.c"
void coral_gpu_init(void) {}
#endif
