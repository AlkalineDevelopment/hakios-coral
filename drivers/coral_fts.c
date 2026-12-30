// SPDX-License-Identifier: APSL-2.0
// Coral adaptation of ios-flame's GENI SE4 and RPMh bring-up (patches
// 0062, 0085 and 0086), the ios-flame contributors, 2026. See NOTICE.md.
// This file, 2026-12-26: opt-in XNU driver with a read-only status ABI.
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <sys/board/input.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include "board.h"
#include "kernel.h"
#include "coral_report.h"
#include "coral_vrm.h"
#include "coral_ufs_profile.h"
#include "coral_quiet.h"

#define CORAL_SE4_VOTE (1u<<14)
#define CORAL_WRAP0_VOTES (15u<<6)
#define CORAL_VOTE_REG 0x5200c
#define CORAL_SOUTH 0x03d00000u
#define CORAL_TCS 0xd00u

static struct {
    vm_offset_t gpio, gcc, rsc, se, locator, db;
    struct coral_rails rails;
    struct coral_report report;
    bool clock_added;
} ft;
static struct coral_report published;
static uint64_t inherited_pins;
static uint32_t inherited_vote;

// One writer publishes the initial TLMM state before any pin or clock
// change. A terminal report needs no locks and performs no hardware I/O.
bool coral_fts_inherited(uint64_t *pins, uint32_t *vote);
bool coral_fts_inherited(uint64_t *pins, uint32_t *vote)
{
    uint32_t value=__atomic_load_n(&inherited_vote,__ATOMIC_ACQUIRE);
    if (!value) return false;
    *pins=__atomic_load_n(&inherited_pins,__ATOMIC_RELAXED);
    *vote=value&0xffff;
    return true;
}
static LCK_GRP_DECLARE(fts_lck_grp,"coral-fts");
static LCK_SPIN_DECLARE(fts_lock,&fts_lck_grp);

static void publish(void)
{
    lck_spin_lock(&fts_lock);
    published=ft.report;
    lck_spin_unlock(&fts_lock);
}

static int sysctl_fts SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp,arg1,arg2)
    struct coral_report value;
    lck_spin_lock(&fts_lock);
    value=published;
    lck_spin_unlock(&fts_lock);
    return SYSCTL_OUT(req,&value,sizeof(value));
}

SYSCTL_DECL(_kern_hakios);
SYSCTL_PROC(_kern_hakios, OID_AUTO, coral_fts, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL,0,sysctl_fts,"S,coral_report","Coral touch bring-up");

static inline uint32_t read32(uintptr_t base, unsigned off)
{
    uint32_t v=*(volatile uint32_t *)(base+off);
    __asm__ volatile("dmb oshld" ::: "memory");
    return v;
}

static inline void write32(uintptr_t base, unsigned off, uint32_t v)
{
    __asm__ volatile("dmb oshst" ::: "memory");
    *(volatile uint32_t *)(base+off)=v;
    __asm__ volatile("dsb osh" ::: "memory");
}

static unsigned check_platform(void)
{
    struct coral_report *r=&ft.report;
    r->stage=FTS_MAP;
    ft.locator=ml_io_map(0xc3f000c,8);
    ft.gcc=ml_io_map(0x100000,0x53000);
    ft.rsc=ml_io_map(0x18220000,0x4000);
    ft.gpio=ml_io_map(CORAL_SOUTH,0x81000);
    ft.se=ml_io_map(0x890000,0x4000);
    if (!ft.locator || !ft.gcc || !ft.rsc || !ft.gpio || !ft.se) return 1;
    r->stage=FTS_DATABASE;
    uint32_t db=read32(ft.locator,0), bytes=read32(ft.locator,4);
    if (db!=0x85f20000 || bytes!=0x1148 || !coral_db_range(db,bytes)) return 2;
    ft.db=ml_io_map(db,bytes);
    if (!ft.db) return 3;
    unsigned error=coral_lookup(ft.db,bytes,read32,&ft.rails);
    if (error) return 10+error;
    if (ft.rails.digital!=0x42100 || ft.rails.analog!=0x41300) return 4;
    r->rsc=read32(ft.rsc,0);
    r->slots=read32(ft.rsc,12);
    if (r->rsc!=0x10700 || r->slots!=0x800c8104) return 5;
    static const uint8_t pins[]={51,52,53,54,122,126,127,128};
    uint64_t state=0;
    for (unsigned i=0;i<sizeof(pins);++i) {
        uint32_t cfg=read32(ft.gpio,pins[i]*4096);
        if (r->mode==4) {
            uint32_t io=read32(ft.gpio,pins[i]*4096+4);
            state=(state<<8)|coral_pin_sample(cfg,io);
        }
        if (cfg & 0x23c) r->pins|=1u<<i; // another mux function or output enabled
    }
    if (r->mode==4) {
        uint32_t vote=read32(ft.gcc,CORAL_VOTE_REG)&(CORAL_WRAP0_VOTES|CORAL_SE4_VOTE);
        __atomic_store_n(&inherited_pins,state,__ATOMIC_RELAXED);
        __atomic_store_n(&inherited_vote,0x10000|vote,__ATOMIC_RELEASE);
    }
    if (r->pins) return 6;
    return 0;
}

static unsigned check_engine(void)
{
    struct coral_report *r=&ft.report;
    r->stage=FTS_CLOCK;
    uint32_t prev=read32(ft.gcc,CORAL_VOTE_REG);
    r->vote=prev & (CORAL_WRAP0_VOTES|CORAL_SE4_VOTE);
    if (r->vote!=CORAL_WRAP0_VOTES) return 20;
    if (read32(ft.gcc,0x1761c)!=0x21) return 21;
    r->source=read32(ft.gcc,0x17624);
    if (r->source!=1) return 22;
    write32(ft.gcc,CORAL_VOTE_REG,prev|CORAL_SE4_VOTE);
    ft.clock_added=true;
    uint32_t vote=read32(ft.gcc,CORAL_VOTE_REG);
    r->vote=vote & (CORAL_WRAP0_VOTES|CORAL_SE4_VOTE);
    if (vote!=(prev|CORAL_SE4_VOTE)) return 23;
    // Hardware-controlled slave AHB can look halted while idle.
    static const uint32_t branch[]={0x17004,0x17008,0x17604};
    for (unsigned i=0;i<3;++i) {
        uint32_t v=0;
        for (unsigned us=0;us<2000;us++) {
            v=read32(ft.gcc,branch[i]);
            if (!(v>>31) || (i==1 && (v&2))) break;
            delay(1);
        }
        r->branches=(r->branches<<8)|((v>>31)<<7)|(v&3);
        if (v==0xffffffff || ((v>>31) && !(i==1 && (v&2)))) return 24+i;
    }
    r->stage=FTS_ENGINE;
    r->protocol=read32(ft.se,0x68);
    r->status=read32(ft.se,0x40);
    r->tx=read32(ft.se,0xe24);
    r->rx=read32(ft.se,0xe28);
    if (((r->protocol>>8)&255)!=1 || (read32(ft.se,0x64)&1)) return 30;
    if (((r->tx>>24)&63)!=32 || ((r->rx>>24)&63)!=32 ||
        ((r->tx>>16)&63)<4 || ((r->rx>>16)&63)<4) return 31;
    if (r->status & 0x1001) return 32;
    if ((read32(ft.se,0x800)&0xfffffff) || (read32(ft.se,0x804)&0x1ffffff)) return 33;
    return 0;
}

#include "coral_power.h"
#if CORAL_DSU
// LMH uses the same active RPMh sequencer as touch. No dependency on
// touch initialization, and no shared mutable port or completion counts.
unsigned coral_lmh_references(void);
unsigned coral_lmh_references(void)
{
    uint32_t enable=0;
    if (!PE_parse_boot_argn("coral_lmh",&enable,sizeof(enable)) || enable!=1) return 1;
    vm_offset_t locator=ml_io_map(0x0c3f000c,8);
    if (!locator) return 2;
    unsigned addr=read32(locator,0),bytes=read32(locator,4);
    if (addr!=0x85f20000 || bytes!=0x1148 || !coral_db_range(addr,bytes)) return 3;
    vm_offset_t db=ml_io_map(addr,bytes);
    struct coral_tcs port={.isens=true};
    if (!db) return 4;
    unsigned rc=coral_lookup_pair(db,bytes,read32,&port.rails,true);
    if (rc) return 10+rc;
    port.rsc=ml_io_map(0x18220000,0x4000);
    if (!port.rsc || read32(port.rsc,0)!=0x10700 || read32(port.rsc,12)!=0x800c8104)
        return 5;
    hakios_rpmh_lock();
    rc=tcs_request(&port);
    if (!rc) rc=tcs_request(&port);
    hakios_rpmh_unlock();
    return rc;
}
#endif
#include "coral_geni.h"
#include "coral_contacts.h"
#include "coral_digitizer.h"
#if CORAL_USB
#include "coral_hands.h"
extern struct coral_hand coral_lab_hand;   // coral_usb_service.h
extern uint64_t coral_person_ms,coral_mac_ms;   // coral_scan_service.h
static uint64_t touch_ms(void)
{
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
    return ns/NSEC_PER_MSEC;
}
#endif

extern bool coral_digitizer_allowed(void);
extern bool coral_trial_finished(void);
extern void coral_vote_lock(void);
extern void coral_vote_unlock(void);
extern uint64_t coral_touch_begin(void);
extern void coral_touch_send(void *bytes,unsigned length);
extern void coral_hitch_touch(void);       // coral_hitch.h, in builds with CORAL_USB
extern void coral_touched(void);           // coral_governor.h
extern void coral_touch_end(void);

// Only stage and error are needed by the panic display. Do not take the
// hardware or publication locks from that path.
static unsigned fts_progress;
unsigned coral_fts_progress(void);
unsigned coral_fts_progress(void)
{
    return __atomic_load_n(&fts_progress,__ATOMIC_ACQUIRE);
}

static void ft_wait(unsigned ms)
{
    uint64_t deadline;
    clock_interval_to_deadline(ms,NSEC_PER_MSEC,&deadline);
    (void)assert_wait_deadline((event_t)&ft,THREAD_UNINT,deadline);
    thread_block(THREAD_CONTINUE_NULL);
}

enum { PIN_IRQ=122, PIN_SWITCH=126, PIN_RESET=127, PIN_RATE=128 };
static const uint8_t ft_pins[]={PIN_RESET,PIN_IRQ,PIN_SWITCH,PIN_RATE,51,52,53,54};
static struct { uint32_t cfg, latch; } ft_saved[sizeof(ft_pins)];
static unsigned ft_owned;

static bool pin_drive(unsigned pin, bool high)
{
    unsigned io=pin*4096+4;
    uint32_t data=read32(ft.gpio,io);
    if (data==0xffffffff) return false;
    write32(ft.gpio,io,(data&~2u)|(high?2u:0u));
    return (read32(ft.gpio,io)&2)==(high?2u:0u);
}

// The controller times its scans by this line: high while the panel runs at 90 Hz.
void coral_touch_rate(bool fast);
void coral_touch_rate(bool fast)
{
    static bool said;
    if ((coral_fts_progress()>>8)<FTS_ACTIVE || pin_drive(PIN_RATE,fast) || said) return;
    said=true;
    printf("CORAL touch does not follow the panel's rate\n");
}

static bool pin_take(unsigned count)
{
    while (ft_owned<count) {
        unsigned i=ft_owned, pin=ft_pins[i], off=pin*4096;
        uint32_t v=read32(ft.gpio,off);
        if (v&0x23c) return false;
        ft_saved[i].cfg=v;
        uint32_t cfg=pin<=54 ? 0x84 : (pin==PIN_IRQ ? 0 : 0x200);
        ft_owned++;
        if (cfg&0x200) {
            ft_saved[i].latch=read32(ft.gpio,off+4)&2;
            if (!pin_drive(pin,false)) return false;
        }
        write32(ft.gpio,off,(v&~0x3ffu)|cfg);
        if ((read32(ft.gpio,off)&0x3ffu)!=cfg) return false;
    }
    return true;
}

static bool pin_restore(void)
{
    bool ok=true;
    if (ft_owned && (read32(ft.gpio,PIN_RESET*4096)&0x200))
        ok=pin_drive(PIN_RESET,false);
    while (ft_owned) {
        unsigned i=--ft_owned, pin=ft_pins[i], off=pin*4096;
        write32(ft.gpio,off,ft_saved[i].cfg);
        if (read32(ft.gpio,off)!=ft_saved[i].cfg) ok=false;
        if (pin>=126 && !pin_drive(pin,ft_saved[i].latch!=0)) ok=false;
    }
    return ok;
}

static unsigned identify(void)
{
    struct coral_report *r=&ft.report;
    r->stage=FTS_IDENTIFY;
    if (r->vote!=0x43c0 || r->branches!=0x8200 || r->protocol!=0x100 ||
        r->status || r->tx!=0x20102964 || r->rx!=0x20104900) return 36;
    // Take reset low before requesting power. Keep the display rate select
    // low and route the touchscreen to the application processor.
    if (!pin_take(4)) return 37;
    hakios_rpmh_lock();
    struct coral_tcs port={.rsc=ft.rsc,.rails=ft.rails};
    unsigned err=tcs_request(&port);
    if (!err) {
        ft_wait(1);
        err=tcs_request(&port);
    }
    ft.report.rails=port.completed;
    hakios_rpmh_unlock();
    if (err) return err;
    ft_wait(5);
    if (!pin_take(sizeof(ft_pins))) return 38;
    err=se_configure();
    if (err) return err;
    ft_wait(10);
    if (!pin_drive(PIN_RESET,true)) return 39;
    ft_wait(10);
    for (unsigned i=0; i<200; ++i) {
        uint8_t event[8];
        r->irq=read32(ft.gpio,PIN_IRQ*4096+4)&1;
        err=read_event(event);
        if (err) return err;
        if (event[0]==3) {
            r->ready=1;
            break;
        }
        if (event[0]==0xf3) return 70;
        ft_wait(5);
    }
    if (!r->ready) return 71;
    return read_id();
}

static unsigned scan_contacts(void)
{
    struct coral_report *r=&ft.report;
    struct coral_contacts state={0};
    r->stage=FTS_SENSE;
    if (!r->ready || r->id!=0x3639 || r->rails!=2) return 80;
    uint8_t command[]={0xa0,0,0xff};
    unsigned err=se_xfer(command,sizeof(command));
    if (err) return err;
    r->stage=FTS_ACTIVE;
    publish();
    uint64_t sender=0;
    if (r->mode==4) {
        sender=coral_touch_begin();
        if (!sender) return 84;
        __atomic_store_n(&fts_progress,r->stage<<8,__ATOMIC_RELEASE);
    }
    // Use the active-low IRQ line as a hint. The periodic fallback reads
    // also keep a missed edge from leaving a contact down indefinitely.
    // Keep the open touch test bounded. A registered iOS digitizer
    // follows shutdown and bus errors, not a particular test duration.
    uint64_t end=0;
    if (!sender) clock_interval_to_deadline(130,NSEC_PER_SEC,&end);
    for (unsigned tick=0; sender || (tick<17000u && mach_absolute_time()<end); ++tick) {
        if (sender && coral_trial_finished()) return 0;
        uint32_t irq=read32(ft.gpio,PIN_IRQ*4096+4);
        if (irq==0xffffffff) return 81;
        r->irq=irq&1;
        if (!r->irq || tick%(sender ? 16 : 8)==0) {
            for (unsigned i=0; i<32; ++i) {
                uint8_t event[8];
                err=read_event(event);
                if (err) return err;
                if (!event[0]) break;
                if (event[0]==0xff || event[0]==0xf3 || event[0]==3) return 82;
                struct coral_sample s=contact_decode(&state,event);
                if (s.action==CONTACT_INVALID) {
                    r->invalid++;
                    continue;
                }
                if (s.action==CONTACT_NONE) continue;
                uint32_t type=s.action==CONTACT_DOWN ? HAKIOS_TOUCH_DOWN :
                              s.action==CONTACT_MOVE ? HAKIOS_TOUCH_MOVE : HAKIOS_TOUCH_UP;
#if CORAL_USB
                __atomic_store_n(&coral_person_ms,touch_ms(),__ATOMIC_RELEASE);
#endif
                if (sender) {
                    struct coral_digitizer_frame frame;
                    unsigned n=coral_digitizer_encode(&frame,&state,s,mach_absolute_time(),sender);
                    if (!n) return 85;
                    coral_touch_send(&frame,n);
                    coral_touched();
#if CORAL_USB
                    coral_hitch_touch();
#endif
                } else hakios_touch_post(type,s.id,s.x,s.y);
                r->contacts++;
            }
            publish();
        }
#if CORAL_USB
        // The finger of the lab cable goes the way of the real ones.
        if (sender) {
            struct coral_sample s=hands_step(&coral_lab_hand,&state,touch_ms());
            if (s.action!=CONTACT_NONE) {
                __atomic_store_n(&coral_mac_ms,touch_ms(),__ATOMIC_RELEASE);
                struct coral_digitizer_frame frame;
                unsigned n=coral_digitizer_encode(&frame,&state,s,mach_absolute_time(),sender);
                if (!n) return 85;
                coral_touch_send(&frame,n);
                coral_touched();
                coral_hitch_touch();
            }
        }
#endif
        ft_wait(sender ? 4 : 8);
    }
    return 83; // Failsafe in case the timed test client did not restart.
}

static void probe(void *arg, wait_result_t result)
{
#pragma unused(arg,result)
    unsigned err=check_platform();
    // SE4 and the battery gauge on SE7 share a clock vote register.
    coral_vote_lock();
    if (!err) err=check_engine();
    coral_vote_unlock();
    if (!err && ft.report.mode>=2) err=identify();
    if (!err && ft.report.mode>=3) err=scan_contacts();
    if (ft.report.mode==4) coral_touch_end();
    if (ft_owned && !pin_restore() && !err) err=74;
    if (ft.clock_added) {
        coral_vote_lock();
        uint32_t v=read32(ft.gcc,CORAL_VOTE_REG);
        if (v==0xffffffff) err=34;
        else {
            write32(ft.gcc,CORAL_VOTE_REG,v&~CORAL_SE4_VOTE);
            if (read32(ft.gcc,CORAL_VOTE_REG)&CORAL_SE4_VOTE) err=35;
        }
        coral_vote_unlock();
    }
    ft.report.error=err;
    if (ft.report.mode==4)
        __atomic_store_n(&fts_progress,(ft.report.stage<<8)|err,__ATOMIC_RELEASE);
    publish();
    thread_terminate(current_thread());
}

#if CORAL_DSU
#include "coral_ram_service.h"
#endif

void coral_fts_init(void);
void coral_fts_init(void)
{
    const struct hakios_board *b=hakios_board();
    uint32_t mode=0;
    if (!PE_parse_boot_argn("coral_fts",&mode,sizeof(mode)) || (mode<1 || mode>4) ||
        !b || strcmp(b->name,"coral") || strcmp(b->soc,"sm8150")) return;
    if (mode==4) {
        if (!coral_digitizer_allowed()) return;
        __atomic_store_n(&fts_progress,FTS_MAP<<8,__ATOMIC_RELEASE);
    }
    ft.report.mode=mode;
    publish();
    thread_t thread;
    if (kernel_thread_start(probe,NULL,&thread)==KERN_SUCCESS) thread_deallocate(thread);
    else {
        ft.report.error=99;
        if (mode==4) __atomic_store_n(&fts_progress,99,__ATOMIC_RELEASE);
        publish();
    }
#if CORAL_DSU
    if (mode==4) ram_start();
#endif
}
