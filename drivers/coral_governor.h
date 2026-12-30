// SPDX-License-Identifier: APSL-2.0
// Included by coral_startup.h on the physical DSU path. Only this worker
// writes OSM. The slower battery and skin sampler publishes one snapshot.
#pragma once
#include "coral_lmh_irq.h"
#include "coral_ram.h"

extern bool coral_cpu_map_ready(void);
extern void coral_cores_say(void);
extern unsigned coral_lmh_references(void);
extern bool coral_idle_ticks(unsigned logical,uint64_t *ticks);
static uint64_t coral_governor_at;
static unsigned coral_cooling_input;
// One writer. The panel samples these counters without touching the hardware.
static unsigned coral_die_recovered,coral_die_missing,coral_limit_low_mhz[2];
// Milliseconds since boot of the last touch report, and of the last frame.
extern uint64_t coral_touch_ms;
extern uint64_t coral_frame_at;
extern uint32_t coral_ram_waiting;     // coral_ram_service.h
static uint64_t coral_ms_now(void)
{
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
    return ns/NSEC_PER_MSEC;
}
void coral_touched(void);
void coral_rate_wake(void);     // coral_scan_service.h
void coral_touched(void)
{
    uint64_t now=coral_ms_now(),before=__atomic_exchange_n(&coral_touch_ms,now,__ATOMIC_RELAXED);
    if (now-before>CORAL_TOUCH_MS) thread_wakeup((event_t)&coral_governor_at);      // It may be resting
    coral_rate_wake();
}

// The kernel's app bookkeeping: an app has just come to the front. Called with
// its lock held, so only two words are touched.
static uint64_t coral_app_ms;
static uint32_t coral_app_live,coral_app_count;
void coral_app_front(void);
void coral_app_front(void)
{
    uint64_t now=coral_ms_now();
    if (!coral_app_wanted(now,__atomic_load_n(&coral_touch_ms,__ATOMIC_RELAXED))) return;
    __atomic_store_n(&coral_app_ms,now,__ATOMIC_RELAXED);
    __atomic_fetch_add(&coral_app_count,1,__ATOMIC_RELAXED);
}
bool coral_app_starting(void);
bool coral_app_starting(void) { return __atomic_load_n(&coral_app_live,__ATOMIC_RELAXED); }

enum { CORAL_INPUT_VALID=1u<<6, CORAL_LOAD_SAMPLES=20000/CORAL_UP_US, CORAL_CALM=CORAL_UTIL_MAX/5 };

static bool coral_controlled(void)
{
    return coral_clock_mode==2 || coral_clock_mode==3;
}

static struct coral_lmh_report coral_lmh_snapshot(void)
{
    struct coral_lmh_report r={
        .status=__atomic_load_n(&coral_lmh_status,__ATOMIC_ACQUIRE),
        .thermal=__atomic_load_n(&coral_lmh_thermal,__ATOMIC_ACQUIRE),
        .rate=__atomic_load_n(&coral_lmh_rates,__ATOMIC_ACQUIRE)
    };
    for (unsigned g=0;g<2;g++)
        r.events[g]=__atomic_load_n(&coral_lmh_events[g],__ATOMIC_RELAXED);
    if ((r.status>=CORAL_LMH_ABI && r.status<CORAL_LMH_TOPOLOGY) ||
        r.status==CORAL_LMH_REFERENCE || r.status==CORAL_LMH_FREQ_CAP) r.error=coral_lmh_error;
    return r;
}

unsigned coral_lmh_ready(void);
unsigned coral_lmh_ready(void)
{
    return __atomic_load_n(&coral_lmh_status,__ATOMIC_ACQUIRE)==CORAL_LMH_READY;
}

static bool coral_governor_live(void)
{
    uint64_t at=__atomic_load_n(&coral_governor_at,__ATOMIC_ACQUIRE);
    return coral_controlled() &&
        __atomic_load_n(&coral_lmh_status,__ATOMIC_ACQUIRE)==CORAL_LMH_READY &&
        !(__atomic_load_n(&coral_lmh_thermal,__ATOMIC_ACQUIRE)&(1u<<28)) &&
        (__atomic_load_n(&coral_cooling_input,__ATOMIC_ACQUIRE)&CORAL_INPUT_VALID) &&
        coral_sample_current(at,mach_absolute_time(),coral_sensor_limit/2);
}

// A missing reading can be repeated. An implausible one with VALID set is
// an answer and never waits.
enum { CORAL_DIE_MISSED=1,CORAL_DIE_NONSENSE=2 };

static int32_t coral_read_tsens(unsigned controller,unsigned channel,unsigned *faults)
{
    const volatile uint32_t *reg=(const volatile uint32_t *)(coral_tm[controller]+0xa0+4*channel);
    // Match coral's tsens2xxx_get_temp fast path. Only retry a missing
    // VALID bit. Never use an unconfirmed sample to authorize a boost.
    for (unsigned attempt=0;attempt<3;attempt++) {
        uint32_t raw=*reg;
        if (raw==UINT32_MAX) break;
        int32_t t=th_tsens_tenths(raw);
        if (t!=TH_NONE) {
            if (attempt) __atomic_add_fetch(&coral_die_recovered,1,__ATOMIC_RELAXED);
            return t;
        }
        if (raw&TSENS_VALID) {
            __atomic_add_fetch(&coral_die_missing,1,__ATOMIC_RELAXED);
            *faults|=CORAL_DIE_NONSENSE;
            return TH_NONE;
        }
    }
    __atomic_add_fetch(&coral_die_missing,1,__ATOMIC_RELAXED);
    *faults|=CORAL_DIE_MISSED;
    return TH_NONE;
}

struct coral_mitigation {
    struct coral_die die;
    unsigned active,pending,step[2],limit[3],applied;
    int previous;
    uint64_t missed;    // start of the poll that first missed an input
    bool valid;
};

// Only a retry at least one poll later turns a missed input into a failed
// one. Until then the last valid ceilings hold. Nothing is held before the
// first complete sample. A poll for an interrupt comes too soon to count.
static bool coral_die_valid(struct coral_mitigation *m,unsigned faults,uint64_t now,uint64_t retry)
{
    if (!faults) { m->missed=0; return true; }
    if (!m->missed) m->missed=now;
    return m->valid && !(faults&CORAL_DIE_NONSENSE) && now-m->missed<retry;
}

// Sample the CPU channels independently from the diagnostic display.
// Poll the two OSM limit registers on Google's 10 ms mitigation interval.
static void coral_mitigate(struct coral_mitigation *m,unsigned pending,uint64_t now,uint64_t retry)
{
    int32_t tm[16]={0};
    unsigned faults=0;
    for (unsigned i=0;i<12;i++) {
        unsigned ch=i<4 ? i+1 : i+3;
        tm[ch]=coral_read_tsens(0,ch,&faults);
    }
    tm[15]=coral_read_tsens(0,15,&faults);
    int gpu=coral_read_tsens(1,11,&faults),pop=coral_read_tsens(1,3,&faults);
    struct coral_die d=coral_die_update(m->die.tripped,tm,gpu);
#if CORAL_GPU
    coral_gpu_heat_input(tm[15]!=TH_NONE && gpu!=TH_NONE,tm[15]>gpu ? tm[15] : gpu);
    // cpuss-0 only serves the GPU's skin rule and never fails the CPU's poll.
    unsigned spare=0,input=__atomic_load_n(&coral_cooling_input,__ATOMIC_ACQUIRE);
    int cpuss=coral_read_tsens(0,5,&spare);
    int skin=(int)(__atomic_load_n(&skin_reading,__ATOMIC_ACQUIRE)&16383)*10;
    coral_gpu_skin_input((input&CORAL_INPUT_VALID) && tm[15]!=TH_NONE && cpuss!=TH_NONE,input&63,skin,tm[15],cpuss);
#endif
    if (d.shutdown) { m->valid=false; coral_thermal_off(); return; }
    d.isolated=coral_isolate(m->die.isolated,d.isolated);
    if (d.isolated!=m->die.isolated)
        sched_perfcontrol_update_recommended_cores_reason(
            coral_logical_mask(255u^d.isolated),REASON_CLPC_SYSTEM,0);
    m->die=d;
    m->valid=coral_die_valid(m,faults,now,retry);
    m->active=coral_lmh_active(m->active,tm);
    if (pop!=TH_NONE) {
        for (unsigned g=1;g<3;g++) {
            unsigned count=coral_clock_steps[g].count;
            unsigned step=coral_pop_step(m->step[g-1],count,m->previous,pop);
            m->step[g-1]=step;
        }
        m->previous=pop;
    }
    if (m->valid && coral_pop_limit(m->step)!=m->applied) {
        __atomic_store_n(&coral_governor_mark,2,__ATOMIC_RELEASE);
        int rc=coral_pop_vote(&coral_lmh_transport,coral_lmh_buffer(&coral_lmh_mailbox),
                              coral_lmh_physical,m->step,&m->applied);
        if (rc) {
            coral_lmh_error=rc;
            __atomic_store_n(&coral_lmh_status,CORAL_LMH_FREQ_CAP,__ATOMIC_RELEASE);
            m->valid=false;
            return;
        }
        // Google starts limit polling after an explicit FCAP vote too.
        gic_v3_spi_mask(65);
        __atomic_fetch_or(&coral_lmh_pending,2,__ATOMIC_RELEASE);
        pending|=2;
        m->pending&=~2u;
    }
    // A frequency vote from any one of CPU4..7 constrains their shared
    // LMH domain. Apply the resulting ceiling to both OSM tables.
    unsigned rates=0,limit[2];
    for (unsigned g=0;g<2;g++) {
        limit[g]=coral_lmh_khz(coral_clock_domains[g][CORAL_LMH_LIMIT/4]);
        unsigned mhz=(limit[g]+500)/1000;
        rates|=mhz<<(16*g);
        // The live limit can recover before the next panel swap. Retain
        // only nonzero restrictions observed during active mitigation.
        if ((pending&(1u<<g)) && limit[g] && !coral_lmh_recovered(g,limit[g])) {
            unsigned old=__atomic_load_n(&coral_limit_low_mhz[g],__ATOMIC_RELAXED);
            if (!old || mhz<old)
                __atomic_store_n(&coral_limit_low_mhz[g],mhz,__ATOMIC_RELAXED);
        }
        if ((pending&m->pending&(1u<<g)) && coral_lmh_recovered(g,limit[g])) {
            coral_lmh_rearm(g);
            pending&=~(1u<<g);
        }
    }
    m->pending=pending;
    for (unsigned g=0;g<3;g++)
        m->limit[g]=coral_die_limit(g,pending,limit[g!=0],m->applied);
    unsigned status=d.isolated | d.severe<<8 | m->active<<16 |
        (m->step[0]<<18) | (m->step[1]<<23) | ((unsigned)!m->valid<<28) | (pending<<29);
    __atomic_store_n(&coral_lmh_rates,rates,__ATOMIC_RELEASE);
    __atomic_store_n(&coral_lmh_thermal,status,__ATOMIC_RELEASE);
}

static void coral_governor(void *arg,wait_result_t result)
{
#pragma unused(arg,result)
    coral_quiet("coral: processor speed");
    static struct coral_load_sample history[CORAL_LOAD_SAMPLES];
    struct coral_mitigation cooling={.previous=TH_NONE};
    uint64_t interval,thermal,checked=0,last[3]={0};
    clock_interval_to_absolutetime_interval(CORAL_UP_US,NSEC_PER_USEC,&interval);
    clock_interval_to_absolutetime_interval(10,NSEC_PER_MSEC,&thermal);
    bool demand=coral_clock_mode==2;
    if (!demand) interval=thermal;
    unsigned pos=0;
    struct coral_app_boost app={0};
    bool avoided=false,told=false;
    while (!__atomic_load_n(&coral_finished,__ATOMIC_ACQUIRE)) {
        uint64_t start=mach_absolute_time();
        __atomic_store_n(&coral_governor_mark,1,__ATOMIC_RELEASE);
        unsigned pending=__atomic_load_n(&coral_lmh_pending,__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&coral_lmh_status,__ATOMIC_ACQUIRE)!=CORAL_LMH_READY) {
            cooling.valid=false;
        } else if (!checked || start-checked>=thermal || (pending&~cooling.pending)) {
            coral_mitigate(&cooling,pending,start,thermal);
            checked=start;
        }
        __atomic_store_n(&coral_governor_mark,3,__ATOMIC_RELEASE);
        struct coral_load_sample sample={0};
        bool valid=cooling.valid;
        if (demand) for (unsigned i=0;i<8;i++)
            if (!coral_idle_ticks(i,&sample.idle[i])) valid=false;
        sample.at=mach_absolute_time();
        unsigned util[3]={0},busy[3]={0};           // What to run at, and what was really done
        uint64_t ms;
        absolutetime_to_nanoseconds(sample.at,&ms);
        bool touched=coral_touch_active(ms/NSEC_PER_MSEC,__atomic_load_n(&coral_touch_ms,__ATOMIC_RELAXED),
                                        __atomic_load_n(&coral_frame_at,__ATOMIC_RELAXED));
        if (demand) {
            struct coral_load_sample *base=history[pos].at ? &history[pos] : &history[0];
            coral_busy_domains(base,&sample,cooling.die.isolated,util);
            unsigned busiest=util[0]>util[1] ? util[0] : util[1];
            if (util[2]>busiest) busiest=util[2];
            bool starting=coral_app_boosted(&app,ms/NSEC_PER_MSEC,__atomic_load_n(&coral_app_ms,__ATOMIC_RELAXED),busiest);
            __atomic_store_n(&coral_app_live,starting,__ATOMIC_RELAXED);
            if (touched) {
                unsigned recent[3];
                coral_busy_domains(&history[(pos+CORAL_LOAD_SAMPLES-CORAL_TOUCH_SAMPLES)%CORAL_LOAD_SAMPLES],
                                   &sample,cooling.die.isolated,recent);
                for (unsigned i=0;i<3;i++) {
                    busy[i]=util[i]>recent[i] ? util[i] : recent[i];
                    util[i]=coral_touch_util(util[i],recent[i]);
                }
            }
            if (starting) for (unsigned i=0;i<3;i++) busy[i]=util[i]=CORAL_UTIL_MAX;
            history[pos]=sample;
            pos=(pos+1)%CORAL_LOAD_SAMPLES;
        }
        __atomic_store_n(&coral_governor_mark,4,__ATOMIC_RELEASE);
        unsigned input=__atomic_load_n(&coral_cooling_input,__ATOMIC_ACQUIRE);
        uint64_t healthy=__atomic_load_n(&coral_healthy_at,__ATOMIC_ACQUIRE);
        bool fresh=valid && (input&CORAL_INPUT_VALID) &&
            coral_sample_current(healthy,mach_absolute_time(),coral_sensor_limit/2);
        bool cut=false;
        unsigned ceiling[3]={0};
        for (unsigned g=0;g<3;g++) {
            struct coral_steps *s=&coral_clock_steps[g];
            unsigned cap=fresh ? coral_clock_ceiling(s,g,input&63,cooling.limit[g]) : 0;
            ceiling[g]=cap;
            uint64_t ns;
            absolutetime_to_nanoseconds(sample.at-last[g],&ns);
            unsigned row=demand ? coral_clock_level(s,g,util[g],cap,ns/NSEC_PER_USEC,touched) :
                (s->inherited<cap ? s->inherited : cap);
            if (row==s->level && start!=checked) continue;
            if (cap<s->level) cut=true;
            bool changed=row!=s->level;
            if (!coral_clock_vote(s,coral_clock_domains[g],g,row)) {
                char text[24];
                snprintf(text,sizeof(text),"GUARD CLOCK %u",g);
                coral_guard_reset(text);
                thread_terminate(current_thread());
                return;
            }
            if (changed) last[g]=mach_absolute_time();
        }
        // XNU's own way to rest a hot core: threads go to it only while none of the
        // others is free, and leave it when one is. Otherwise it is the first choice.
        // A set has no use for the bit of a processor that is not its own, so both
        // sets are told.
        bool slow=coral_prime_slow(ceiling[1],ceiling[2]);
        if (slow!=avoided || !told) {
            uint64_t mask=coral_logical_mask(1u<<7);
            for (unsigned set=0;set<2;set++)
                sched_perfcontrol_edge_cpu_rotation_bitmasks_set(set,slow ? 0 : mask,slow ? mask : 0);
            avoided=slow;
            told=true;
        }
        // The cache they share follows the fastest group that works.
        unsigned shared=0,waiting=0;
        bool lively=fresh && (touched || __atomic_load_n(&coral_app_live,__ATOMIC_RELAXED));
        for (unsigned g=0;g<3 && lively;g++) {
            unsigned mib=busy[g]>=CORAL_RAM_WORKS ? coral_ram_for_cpu(g,coral_rates[g][coral_clock_steps[g].level]) : 0;
            if (mib>waiting) waiting=mib;
        }
        __atomic_store_n(&coral_ram_waiting,waiting,__ATOMIC_RELEASE);
        for (unsigned g=0;g<3 && fresh;g++) {
            unsigned mhz=!demand || util[g]>=CORAL_L3_IDLE ?
                coral_l3_for(g,coral_rates[g][coral_clock_steps[g].level]) : 0;
            if (mhz>shared) shared=mhz;
        }
        shared=coral_l3_floor(shared,lively);
        if (!fresh) coral_l3.raised=0;      // At once, as the processors without their sensors
        uint64_t sampled;
        absolutetime_to_nanoseconds(sample.at,&sampled);
        (void)coral_l3_vote(&coral_l3,shared,sampled/NSEC_PER_USEC);
        if (cut) __atomic_add_fetch(fresh ? &coral_reductions : &coral_input_drops,1,__ATOMIC_RELAXED);
        if (fresh) __atomic_store_n(&coral_governor_at,sample.at,__ATOMIC_RELEASE);
        // Never spin or try to catch up on missed deadlines. With nobody at the phone and
        // little to do a look every four milliseconds will do, two thousand a second kept
        // a core from its rest all day.
        bool calm=demand && history[pos].at && !touched && fresh && !__atomic_load_n(&coral_app_live,__ATOMIC_RELAXED) &&
            util[0]<CORAL_CALM && util[1]<CORAL_CALM && util[2]<CORAL_CALM;
        uint64_t pace=calm ? interval*8 : interval;
        uint64_t now=mach_absolute_time(),deadline=start+pace;
        if (deadline<=now) deadline=now+pace;
        __atomic_store_n(&coral_governor_mark,5,__ATOMIC_RELEASE);
        (void)assert_wait_deadline((event_t)&coral_governor_at,THREAD_UNINT,deadline);
        thread_block(THREAD_CONTINUE_NULL);
    }
    thread_terminate(current_thread());
}

static void coral_governor_start(void)
{
    if (!coral_controlled() || __atomic_load_n(&coral_lmh_status,__ATOMIC_ACQUIRE)) return;
    unsigned status=coral_cpu_map_ready() ? coral_lmh_start() : CORAL_LMH_TOPOLOGY;
    if (status!=CORAL_LMH_TOPOLOGY) coral_cores_say();
    if (status==CORAL_LMH_READY) {
        coral_lmh_error=(int)coral_lmh_references();
        if (coral_lmh_error) status=CORAL_LMH_REFERENCE;
    }
    if (status==CORAL_LMH_READY) status=coral_lmh_attach();
    if (status==CORAL_LMH_READY) {
        thread_t worker;
        // A complete governor sample is separately required for handoff.
        __atomic_store_n(&coral_lmh_status,CORAL_LMH_READY,__ATOMIC_RELEASE);
        if (kernel_thread_start(coral_governor,NULL,&worker)==KERN_SUCCESS) {
            thread_deallocate(worker);
            return;
        }
        gic_v3_spi_detach(65);
        gic_v3_spi_detach(64);
        status=CORAL_LMH_WORKER;
    }
    __atomic_store_n(&coral_lmh_status,status,__ATOMIC_RELEASE);
}
