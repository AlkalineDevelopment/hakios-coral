// SPDX-License-Identifier: MIT
// Link the board worker against deterministic clock, interrupt, thermal
// and kernel-thread substitutes. No SMC or device access on the host.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../drivers/coral_clock_control.h"
#include "../drivers/coral_l3.h"

typedef int kern_return_t,wait_result_t,thread_t;
typedef void *event_t;
enum { KERN_SUCCESS, THREAD_UNINT, THREAD_CONTINUE_NULL, REASON_CLPC_SYSTEM,
       TH_NONE=-2730, NSEC_PER_USEC=1000, NSEC_PER_MSEC=1000000 };
static struct coral_steps coral_clock_steps[3];
static struct coral_l3 coral_l3;
static uint32_t cache[1024];
static uint32_t sensor[2][64],regs[3][1024],ack[2];
static uintptr_t coral_tm[2];
static volatile uint32_t *coral_clock_domains[3];
static unsigned coral_lmh_status,coral_lmh_rates,coral_lmh_thermal;
static int coral_lmh_error;
static struct coral_lmh_storage coral_lmh_mailbox;
static const uint64_t coral_lmh_physical=0x101004000ULL;
static uint64_t time_now=1000000000ULL,deadline,coral_healthy_at,coral_sensor_limit=6000000000ULL;
static unsigned coral_clock_mode=2,coral_reductions,coral_input_drops;
static bool coral_finished;
static unsigned attached,masked,detached,fail_irq,fail_start,fail_ref,fail_thread;
static unsigned off,reset,step,recommended,starts,fcap,fail_cap;
static void (*entry)(void *,int);
static void (*interrupts[2])(void *,uint32_t);
#define TSENS_VALID (1u<<21)
// Let the simulated sensor publish a new status between volatile reads.
static unsigned reads,ready_after;
static int th_tsens_tenths(uint32_t raw)
{
    if (++reads==ready_after) sensor[0][49]=TSENS_VALID|851;
    if (!(raw&TSENS_VALID)) return TH_NONE;
    int t=(int32_t)(raw<<20)>>20;
    return t < -400 || t > 1500 ? TH_NONE : t;
}
static void coral_thermal_off(void) { ++off; }
static void coral_guard_reset(const char *why) { assert(!strncmp(why,"GUARD CLOCK ",12)); ++reset; }
static uint64_t mach_absolute_time(void) { return time_now; }
static void clock_interval_to_absolutetime_interval(unsigned n,unsigned unit,uint64_t *v)
{ *v=(uint64_t)n*unit; }
static void absolutetime_to_nanoseconds(uint64_t ticks,uint64_t *ns) { *ns=ticks; }
static void assert_wait_deadline(event_t p,int kind,uint64_t at)
{ assert(p && kind==THREAD_UNINT && at>time_now); deadline=at; }
static void thread_block(int);
static thread_t current_thread(void) { return 1; }
static void thread_terminate(thread_t t) { assert(t==1); }
static void thread_deallocate(thread_t t) { assert(t==1); }
static int kernel_thread_start(void (*fn)(void *,int),void *arg,thread_t *t)
{
    assert(!arg && fn && !entry && attached==3);
    if (fail_thread) return 1;
    entry=fn;
    *t=1;
    return 0;
}
static void sched_perfcontrol_update_recommended_cores_reason(uint64_t mask,int reason,int opts)
{
    assert(mask && mask<=255 && reason==REASON_CLPC_SYSTEM && !opts);
    recommended=(unsigned)mask;
}
static uint64_t avoided[2];
static void sched_perfcontrol_edge_cpu_rotation_bitmasks_set(uint32_t set,uint64_t preferred,uint64_t avoid)
{
    static bool told[2];
    assert(set<2 && preferred+avoid==1);                    // The first processor is one or the other
    assert(!told[set] || avoid!=avoided[set] || !step);     // Told once, not all the time
    told[set]=true;
    avoided[set]=avoid;
}
static void hakios_barrier(void) {}
static uintptr_t ml_io_map(unsigned addr,size_t len)
{
    assert((addr==0x18358808 || addr==0x18350808) && len==4);
    return (uintptr_t)&ack[addr==0x18350808];
}
static unsigned coral_lmh_start(void) { starts++; return fail_start ? fail_start : 1; }
static void publish(struct coral_lmh_page *p) { assert(p==coral_lmh_buffer(&coral_lmh_mailbox)); }
static int invoke(uint32_t fid,uint32_t info,uint64_t a,uint64_t b,uint64_t c,
                  uint64_t ext,uint64_t *answer)
{
    assert(fid==0x42001310 && info==0x15 && a==coral_lmh_physical && b==24);
    assert(c==0x44435653 && ext==a+64 && answer);
    fcap=coral_lmh_buffer(&coral_lmh_mailbox)->value[4];
    return fail_cap ? -4 : 0;
}
static const struct coral_lmh_bus coral_lmh_transport={invoke,publish};
uint64_t coral_frame_at,coral_touch_ms;
uint32_t coral_ram_waiting=1;
static unsigned rate_wakes;
void coral_rate_wake(void);
void coral_rate_wake(void) { rate_wakes++; }    // The panel, back to 90 Hz
static void coral_quiet(const char *name) { assert(strlen(name)<64); }
static unsigned touch_wakes;
static void thread_wakeup(event_t e);
#include "../drivers/coral_governor.h"

static void thread_wakeup(event_t e) { assert(e==(event_t)&coral_governor_at); touch_wakes++; }
bool coral_cpu_map_ready(void) { return fail_start!=CORAL_LMH_TOPOLOGY; }
void coral_cores_say(void) {}
unsigned coral_lmh_references(void) { return fail_ref; }
bool coral_idle_ticks(unsigned cpu,uint64_t *ticks)
{
    assert(cpu<8);
    *ticks=0; // All CPUs busy.
    return true;
}
int gic_v3_spi_attach(uint32_t id,bool edge,void (*handle)(void *,uint32_t),void *ctx)
{
    assert((id==64 || id==65) && !edge && !ctx);
    if (fail_irq==id) return 1;
    interrupts[id-64]=handle;
    attached|=1u<<(id-64);
    return 0;
}
void gic_v3_spi_detach(uint32_t id)
{
    assert(attached&(1u<<(id-64)));
    attached&=~(1u<<(id-64));
    detached|=1u<<(id-64);
}
void gic_v3_spi_mask(uint32_t id)
{
    assert(attached&(1u<<(id-64)));
    masked|=1u<<(id-64);
}
void gic_v3_spi_unmask(uint32_t id)
{
    assert((masked&(1u<<(id-64))) && ack[id-64]==0xff);
    masked&=~(1u<<(id-64));
}

static void setup(void)
{
    for (unsigned g=0;g<3;g++) {
        uint32_t *r=regs[g];
        r[0]=1;
        coral_clock_domains[g]=r;
        r[CORAL_OSM_REQUEST/4]=g ? 0 : 15;
        r[CORAL_LMH_LIMIT/4]=g ? 148 : 93;
        unsigned i=0;
        for (;coral_rates[g][i];i++) {
            unsigned k=coral_rates[g][i];
            r[(CORAL_OSM_LUT+i*CORAL_OSM_STRIDE)/4]=(4u<<16) |
                (k==300000 ? 0 : 0x40000000u+k/19200);
        }
        r[(CORAL_OSM_LUT+i*CORAL_OSM_STRIDE)/4]=r[(CORAL_OSM_LUT+(i-1)*CORAL_OSM_STRIDE)/4];
        assert(coral_steps_init(&coral_clock_steps[g],r,g));
    }
    // Of equal speed or more it stays the first choice.
    assert(!coral_prime_slow(16,19) && !coral_prime_slow(16,16) && !coral_prime_slow(16,12));      // 2131 MHz
    assert(coral_prime_slow(16,9) && coral_prime_slow(16,5));                                      // 1805 and 1402
    assert(!coral_prime_slow(6,5) && !coral_prime_slow(0,0));
    // The shared cache with this phone's speeds, at the lowest
    static const unsigned shared[]={300000,403200,499200,614400,710400,806400,902400,998400,1075200,1171200,1267200,
                                    1344000,1420800,1536000,1612800,1612800};
    cache[0]=1;
    cache[CORAL_OSM_REQUEST/4]=0;
    for (unsigned i=0;i<16;i++)
        cache[(CORAL_OSM_LUT+i*CORAL_OSM_STRIDE)/4]=shared[i]==300000 ? 0 : 0x40000000u+shared[i]/19200;
    assert(coral_l3_init(&coral_l3,cache) && coral_l3_mhz(&coral_l3)==300);
    for (unsigned c=0;c<2;c++) {
        coral_tm[c]=(uintptr_t)sensor[c];
        for (unsigned ch=0;ch<16;ch++) sensor[c][40+ch]=TSENS_VALID|500;
    }
    coral_cooling_input=CORAL_INPUT_VALID;
    coral_healthy_at=time_now;
}

static void check_fast_reads(void)
{
    for (unsigned missing=0;missing<=3;missing++) {
        sensor[0][49]=missing ? 500 : TSENS_VALID|851;
        reads=coral_die_recovered=coral_die_missing=0;
        ready_after=missing;
        unsigned faults=0;
        assert(coral_read_tsens(0,9,&faults)==(missing==3 ? TH_NONE : 851));
        assert(faults==(missing==3 ? CORAL_DIE_MISSED : 0));
        assert(reads==(missing==3 ? 3 : missing+1));
        assert(coral_die_recovered==(missing==1 || missing==2));
        assert(coral_die_missing==(missing==3));
    }
    // Implausible temperatures and a failed MMIO read are never retried.
    unsigned faults=0;
    reads=0;
    ready_after=1;
    sensor[0][49]=TSENS_VALID|1600;
    assert(coral_read_tsens(0,9,&faults)==TH_NONE && reads==1 && faults==CORAL_DIE_NONSENSE);
    sensor[0][49]=UINT32_MAX;
    faults=0;
    assert(coral_read_tsens(0,9,&faults)==TH_NONE && reads==1 && faults==CORAL_DIE_MISSED);
    assert(coral_die_missing==3 && !coral_die_recovered);
    sensor[0][49]=TSENS_VALID|500;
    ready_after=reads=coral_die_missing=0;
}

static void check_error(unsigned status)
{
    coral_lmh_status=detached=0;
    coral_governor_start();
    assert(coral_lmh_snapshot().status==status && !entry && !attached);
    assert(!coral_governor_live());
    unsigned n=starts;
    coral_governor_start();
    assert(n==starts);
}

// Follow the ten millisecond polls. One missed reading holds the ceilings
// until the next poll, a second one drops them. Nonsense never waits.
static bool grace;
static unsigned stage,polled,drops;
static uint64_t missed_at;
static void check_grace(unsigned a,unsigned b,unsigned c)
{
    uint32_t *a9=&sensor[0][49];
    bool full=a==17 && b==16 && c==19,none=!a && !b && !c,live=coral_governor_live();
    assert(!reset && !off && ++step<2000);
    if (reads==polled) {
        // Between the first and the second attempt nothing may change.
        if (stage==5) assert(full && live);
        if (stage==11) assert(a==17 && b==6 && c==5 && live);
        return;
    }
    polled=reads;
    switch (++stage) {
    case 1:                                     // nothing valid to hold yet
        assert(none && !live); *a9=TSENS_VALID|500; break;
    case 2: assert(full); drops=coral_input_drops; *a9=500; break;
    case 3:
        assert(full && live && !(coral_lmh_snapshot().thermal>>28));
        *a9=TSENS_VALID|500; break;
    case 4: assert(full && live && drops==coral_input_drops); *a9=UINT32_MAX; break;
    case 5: assert(full && live); missed_at=time_now; break;
    case 6:
        assert(none && !live && coral_input_drops==drops+1 && time_now-missed_at<=11000000);
        *a9=TSENS_VALID|500; break;
    case 7: assert(full && live); *a9=TSENS_VALID|1600; break;
    case 8: assert(none && !live); *a9=TSENS_VALID|500; break;
    case 9: assert(full && live); *a9=500; break;
    case 10:                                    // an interrupt is not a retry
        assert(full && live);
        missed_at=time_now;
        regs[1][CORAL_LMH_LIMIT/4]=73;
        interrupts[1](NULL,65); break;
    case 11: assert(a==17 && b==6 && c==5 && live && time_now-missed_at<=1000000); break;
    case 12:
        assert(none && !live && time_now-missed_at>=9500000 && time_now-missed_at<=11000000);
        regs[1][CORAL_LMH_LIMIT/4]=148;
        *a9=TSENS_VALID|1100; break;
    case 13: assert(recommended==253 && a==17); *a9=500; break;
    case 14: assert(recommended==253 && a==17 && live); break;
    case 15: assert(recommended==253 && none && !live); coral_finished=true; break;
    default: assert(0);
    }
}

static void thread_block(int action)
{
    assert(action==THREAD_CONTINUE_NULL);
    assert(deadline-time_now==(coral_clock_mode==2 ? 500000 : 10000000));
    time_now=deadline;
    unsigned a=coral_clock_steps[0].level,b=coral_clock_steps[1].level,c=coral_clock_steps[2].level;
    if (grace) { check_grace(a,b,c); return; }
    if (coral_clock_mode==3) {
        assert(!b && !c && !off && !reset && coral_governor_live());
        switch (++step) {
        case 1: assert(a==15); coral_cooling_input|=63; break;
        case 2: assert(a==4); coral_cooling_input=CORAL_INPUT_VALID; break;
        case 3: assert(a==15); coral_finished=true; break;
        default: assert(0);
        }
        return;
    }
    assert(coral_clock_mode==2 && !reset && !off);
    switch (++step) {
    case 2:
        assert(a==17 && b==16 && c==19 && coral_governor_live() && coral_l3_mhz(&coral_l3)==1613);
        sensor[0][49]=TSENS_VALID|800; // A9. No private reset or half-speed limit.
        break;
    case 22:
        assert(a==17 && b==16 && c==19 && !avoided[0] && !avoided[1]);
        assert(!coral_limit_low_mhz[0] && !coral_limit_low_mhz[1]);
        regs[1][CORAL_LMH_LIMIT/4]=73;
        interrupts[1](NULL,65);
        assert(masked==2);
        break;
    case 23:
        assert(a==17 && b==6 && c==5 && !ack[1]);
        assert(!coral_limit_low_mhz[0] && coral_limit_low_mhz[1]==1402);
        assert(coral_lmh_snapshot().events[1]==1);
        regs[1][CORAL_LMH_LIMIT/4]=126;
        break;
    case 43:
        assert(masked==2 && !ack[1] && b==16 && c==15);
        regs[1][CORAL_LMH_LIMIT/4]=148;
        break;
    case 63:
        assert(!masked && ack[1]==0xff && c==19);
        assert(coral_limit_low_mhz[1]==1402);
        coral_cooling_input=CORAL_INPUT_VALID|63;
        break;
    case 64:
        assert(a==4 && b==16 && c==0 && avoided[0]==1 && avoided[1]==1);
        coral_cooling_input=0;
        break;
    case 65:
        assert(!a && !b && !c && !coral_governor_live() && !avoided[0] && !avoided[1]);
        coral_cooling_input=CORAL_INPUT_VALID;
        sensor[0][49]=TSENS_VALID|1100;
        break;
    case 83:
        assert(recommended==253 && (coral_lmh_snapshot().thermal&255)==64);
        sensor[0][49]=TSENS_VALID|1001;
        break;
    case 103:
        assert(recommended==253);
        sensor[0][49]=TSENS_VALID|1000;
        sensor[1][43]=TSENS_VALID|950;
        break;
    case 123:
        assert(recommended==255 && fcap==2323200 && b==15 && c==14);
        sensor[1][43]=TSENS_VALID|949;
        break;
    case 143:
        assert(fcap==UINT32_MAX && b==16 && c==19);
        sensor[0][49]=UINT32_MAX;
        break;
    case 163:                               // the first miss still holds
        assert(a==17 && b==16 && c==19 && coral_governor_live());
        break;
    case 183:
        assert(!a && !b && !c && !coral_governor_live() && coral_l3_mhz(&coral_l3)==300);
        sensor[0][49]=TSENS_VALID|640;
        break;
    case 203:
        assert(coral_governor_live());
        fail_cap=1;
        sensor[1][43]=TSENS_VALID|950;
        break;
    case 223:
        assert(!coral_governor_live() && !a && !b && !c);
        assert(coral_lmh_snapshot().status==CORAL_LMH_FREQ_CAP && coral_lmh_snapshot().error==-4);
        coral_finished=true;
        break;
    default: assert(step<224);
    }
}

int main(void)
{
    uint64_t untouched=coral_touch_ms;
    coral_touch_ms=0;
    coral_touched();
    coral_touched();                                // The next report of the same finger
    assert(rate_wakes==2 && touch_wakes==1);
    coral_touch_ms=untouched;
    setup();
    check_fast_reads();
    fail_start=CORAL_LMH_TOPOLOGY;
    check_error(CORAL_LMH_TOPOLOGY);
    assert(!starts);
    fail_start=CORAL_LMH_COMMAND+4;
    check_error(fail_start);
    fail_start=0;
    fail_ref=49;
    check_error(CORAL_LMH_REFERENCE);
    assert(coral_lmh_snapshot().error==49);
    fail_ref=0;
    regs[1][CORAL_LMH_LIMIT/4]=UINT32_MAX;
    check_error(CORAL_LMH_REGISTER);
    regs[1][CORAL_LMH_LIMIT/4]=148;
    fail_irq=64;
    check_error(CORAL_LMH_IRQ0);
    fail_irq=65;
    check_error(CORAL_LMH_IRQ1);
    assert(detached==1);
    fail_irq=0;
    fail_thread=1;
    check_error(CORAL_LMH_WORKER);
    assert(detached==3);
    fail_thread=coral_lmh_status=0;
    coral_clock_mode=3;
    coral_governor_start();
    assert(entry && !coral_governor_live());
    entry(NULL,0);
    assert(step==3);
    coral_finished=false;
    coral_clock_mode=2;
    step=attached=coral_lmh_status=coral_reductions=0;
    coral_governor_at=0;
    entry=NULL;
    coral_governor_start();
    assert(entry && !coral_governor_live());
    entry(NULL,0);
    assert(step==223 && coral_reductions && coral_input_drops);
    coral_finished=false;
    grace=true;
    step=attached=coral_lmh_status=fail_cap=0;
    masked=coral_lmh_pending=0;
    coral_governor_at=0;
    entry=NULL;
    setup();
    sensor[0][49]=500;
    polled=reads;
    coral_governor_start();
    entry(NULL,0);
    assert(stage==15);
    puts("PASS Coral governor, LMH interrupt recovery, thermal clocks, live guard and faults");
}
