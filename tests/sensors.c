// SPDX-License-Identifier: MIT
// The real samplers, retry rules, guard check and reset path on a simulated
// clock, SPMI arbiter, skin ADC, charger, TSENS block and battery gauge.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../drivers/coral_clock_control.h"
#include "../drivers/coral_tsens.h"
#include "../drivers/coral_return.h"

typedef uintptr_t vm_offset_t;
typedef void *thread_call_param_t;
typedef unsigned thread_call_t;
#ifndef __unused
#define __unused __attribute__((unused))
#endif
enum { NSEC_PER_MSEC=1000000,NSEC_PER_SEC=1000000000,TH_NONE=-2730 };
#define TSENS_VALID (1u<<21)
#define MS 1000000ull
#define SECOND 1000000000ull

static uint64_t now,off_at,reset_at;
static bool spmi_held,vote_held;
static uint64_t mach_absolute_time(void) { return now; }
static void clock_interval_to_deadline(unsigned n,unsigned unit,uint64_t *d) { *d=now+(uint64_t)n*unit; }
static void pause_model(uint64_t ns);
static void delay_for_interval(unsigned n,unsigned unit)
{
    assert(!spmi_held && !vote_held);   // a spin lock and the touch bus mutex
    pause_model((uint64_t)n*unit);
}
static void coral_thermal_off(void) { if (!off_at) off_at=now; }
static void psci_system_reset(void) { if (!reset_at) reset_at=now; }

static uint64_t timer[3];
static void thread_call_enter_delayed(thread_call_t c,uint64_t at) { assert(c && c<3); timer[c]=at; }
static unsigned coral_panel_users,drawn;
static bool panel=true;

static uint64_t coral_temperature,coral_battery,coral_healthy_at,coral_sensor_start,coral_governor_at;
static uint64_t coral_sensor_limit=6*SECOND;
static bool coral_guarded=true,coral_gauge_enabled;
static thread_call_t coral_monitor=1;
static unsigned coral_cooling_input,coral_lmh_status=CORAL_LMH_READY;
enum { CORAL_INPUT_VALID=1u<<6,CORAL_CELL_TEMP=17 };
static bool coral_controlled(void) { return true; }
static void coral_governor_start(void) {}
#include "../drivers/coral_guard_reset.h"
bool coral_startup_end(bool timed,const char *log,const struct coral_return_info *info)
{
    assert(!timed && !log && !info && !spmi_held && !vote_held && coral_guard_reason);
    assert(timer[2]>now && timer[2]<=now+CORAL_GUARD_SHOW*SECOND);   // armed first
    ++drawn;
    return panel;
}

// PM8150L ADC on channel 1 and the PM8150B charger on channel 2.
#define ARB_VERSION_5 0x50000000u
#define ARB_VERSION_7 0x70000000u
#define ARB_WRITE_CHANNEL 0x10000u
#define ARB_WRITE_SIZE 0x1000u
#define SPMI_ID_OF(x) (x)
struct hakios_spmi { uint32_t version; bool system,observer,cnfg,map; vm_offset_t core; };
static uint8_t adc[256],charger[256];
static unsigned transactions,fail_at,fail_count,requests,converting,busy_for;
static int milli;               // skin temperature from the ADC table
static bool converts=true;
static bool PE_parse_boot_argn(const char *n,uint32_t *v,size_t s) { (void)n; (void)s; *v=1; return true; }
static bool hakios_spmi_map(struct hakios_spmi *a)
{ *a=(struct hakios_spmi){ARB_VERSION_5,false,true,true,false,1}; return true; }
static int hakios_spmi_find(const struct hakios_spmi *a,unsigned id,bool *ours)
{ (void)a; *ours=true; return id==0x431 ? 1 : 2; }
static unsigned hakios_spmi_channel_map(const struct hakios_spmi *a,int n) { (void)a; return n==1 ? 0x431 : 0x210; }
static unsigned hakios_spmi_channel_owner(const struct hakios_spmi *a,int n) { (void)a; (void)n; return 0; }
static vm_offset_t hakios_spmi_observer(const struct hakios_spmi *a,int n) { (void)a; return (vm_offset_t)n; }
static vm_offset_t ml_io_map(uintptr_t at,size_t n) { (void)n; return (at-0x0c600000u)/ARB_WRITE_CHANNEL; }
void hakios_spmi_lock(void) { assert(!spmi_held); spmi_held=true; }
void hakios_spmi_unlock(void) { assert(spmi_held); spmi_held=false; }

static bool dropped(void)
{
    assert(spmi_held);
    now+=20000;
    ++transactions;
    return fail_at && transactions>=fail_at && transactions<fail_at+fail_count;
}
static const char *hakios_spmi_read(vm_offset_t ch,uint8_t reg,uint8_t *to,uint32_t n)
{
    if (dropped()) return "dropped";
    memcpy(to,(ch==1 ? adc : charger)+reg,n);
    return NULL;
}
static bool ghost;              // the write lands although its status is lost
static const char *hakios_spmi_write(vm_offset_t ch,uint8_t reg,uint8_t v)
{
    bool lost=dropped();
    if (lost && !ghost) return "dropped";
    if (ch==2) {
        assert((reg==0x61 && v && v<charger[0x61]) || (reg==0x42 && !(v&1)));
        charger[reg]=v;
    } else {
        assert(!(adc[8]&2));    // nothing moves during a conversion
        if (reg==0x47) {
            assert(adc[0x44]==0x4e && adc[0x46]==0x80);
            ++requests;
            adc[8]=converts ? 2 : 0;
            converting=converts ? 2 : 0;
        } else adc[reg]=v;
    }
    return lost ? "dropped" : NULL;
}

static uint32_t sensor[2][64];
static uintptr_t coral_tm[2];
static uint64_t heal_at;        // missing TSENS inputs return at this time
static void pause_model(uint64_t ns)
{
    now+=ns;
    if (converting && !--converting) adc[8]=1;
    if (busy_for && !--busy_for) adc[8]=0;
    if (heal_at && now>=heal_at) {
        for (unsigned c=0;c<2;c++) for (unsigned i=0;i<16;i++) sensor[c][40+i]|=TSENS_VALID;
        heal_at=0;
    }
}
static int32_t th_tsens_tenths(uint32_t raw)
{
    if (!(raw&TSENS_VALID)) return TH_NONE;
    int t=(int32_t)(raw<<20)>>20;
    return t<-400 || t>1500 ? TH_NONE : t;
}

#include "../drivers/coral_gauge_code.h"
static struct coral_gauge_bus coral_gauge;
static struct coral_gauge_sample gauge_reading;
static unsigned gauge_codes[8],gauge_n,polls,withdrawn;   // one code per poll, then OK
static void coral_vote_lock(void) { assert(!vote_held); vote_held=true; }
static void coral_vote_unlock(void) { assert(vote_held); vote_held=false; }
static unsigned coral_gauge_poll(const struct coral_gauge_bus *b,struct coral_gauge_sample *s)
{
    assert(b==&coral_gauge && vote_held);
    now+=MS;
    ++polls;
    unsigned code=gauge_n<8 ? gauge_codes[gauge_n++] : 0;
    *s=code ? (struct coral_gauge_sample){.detail=code>>8} : gauge_reading;
    return code&255;
}
static bool publish_ok=true;
static int told_ma;
static unsigned told_power;
static bool coral_gauge_publish(bool valid,int t,unsigned mv,unsigned percent,int ma,unsigned power)
{
    (void)t; (void)mv; (void)percent;
    told_ma=ma;
    told_power=power;
    if (!valid) ++withdrawn;
    return valid && publish_ok;
}
static void coral_temp_publish(unsigned ch,bool valid,int t) { (void)t; (void)valid; assert(ch==CORAL_CELL_TEMP); }

#include "../drivers/coral_skin_adc.h"
#include "../drivers/coral_sensor_poll.h"

static void set_skin(int mc)
{
    for (unsigned code=1;code<0x7fff;code++) if (coral_skin_temperature(code,&milli) && milli<=mc) {
        adc[0x50]=(uint8_t)code; adc[0x51]=(uint8_t)(code>>8);
        return;
    }
    assert(0);
}

static void reset(void)
{
    now=1000*SECOND;
    off_at=reset_at=heal_at=coral_battery=coral_healthy_at=coral_temperature=0;
    memset(timer,0,sizeof(timer));
    memset(adc,0,sizeof(adc));
    memset(charger,0,sizeof(charger));
    memset(gauge_codes,0,sizeof(gauge_codes));
    adc[0x44]=1;                // selector of the previous owner
    charger[0x61]=20; charger[0x42]=1;
    set_skin(35000);
    transactions=fail_at=fail_count=requests=converting=busy_for=gauge_n=polls=withdrawn=drawn=0;
    converts=panel=publish_ok=true;
    ghost=coral_guard_begun=fcc_stopped=false;
    coral_guard_reason=NULL;
    coral_guard_call=2;
    coral_panel_users=0;
    fcc_level=fcc_error=fcc_changes=fcc_status=skin_flags=0;
    skin_reading=0;
    skin_error=skin_route();
    assert(!skin_error && fcc_observer && fcc_control);
    memset(&skin_loan,0,sizeof(skin_loan));
    coral_gauge_enabled=true;
    coral_gauge_good=false;
    coral_cell_mv=0;
    coral_cooling_input=0;
    coral_lmh_status=CORAL_LMH_READY;
    gauge_reading=(struct coral_gauge_sample){.centigrade100=3000,.mv=4000,.percent=50};
    for (unsigned c=0;c<2;c++) {
        coral_tm[c]=(uintptr_t)sensor[c];
        for (unsigned i=0;i<16;i++) sensor[c][40+i]=TSENS_VALID|500;
    }
    coral_sensor_start=coral_governor_at=now;
    coral_sensor_check(NULL,NULL);
}

static bool worker=true;
// One pass of coral_sensors, then the governor and the guard until the next.
static void second(bool battery)
{
    uint64_t deadline=now+SECOND;
    static uint16_t seq;
    struct coral_tsens_scan scan;
    if (!coral_scan_tsens(&scan)) { coral_thermal_off(); return; }
    coral_temperature=coral_tsens_sample(++seq,(uint16_t)scan.count,(int16_t)scan.hot,(int16_t)scan.hot);
    coral_sensor_tick(battery);
    assert(!spmi_held && !vote_held);
    if (reset_at || off_at) return;
    assert(now<deadline);
    bool fresh=(coral_cooling_input&CORAL_INPUT_VALID) &&
        coral_sample_current(coral_healthy_at,now,coral_sensor_limit/2);
    if (fresh && worker) coral_governor_at=now;
    now=deadline;
    if (now>=timer[1]) coral_sensor_check(NULL,NULL);
}
static bool good(void) { return (coral_cooling_input&CORAL_INPUT_VALID) && !off_at && !reset_at; }
static void start(void)
{
    reset();
    second(false);
    second(true);
    assert(good() && coral_healthy_at && charger[0x61]==20 && adc[0x44]==1);
}
// A failure lasting one attempt leaves no trace. Two attempts drop the clocks
// for that sample only. The guard sees neither.
static void one_blip(void)
{
    uint64_t healthy=coral_healthy_at;
    second(false);
    assert(good() && !withdrawn);
    second(true);
    assert(good() && !withdrawn && coral_healthy_at>healthy && adc[0x44]==1 && !drawn);
    second(false);
    assert(good());
}

static void test_spmi(void)
{
    start();
    unsigned before=transactions;
    set_skin(41500);
    second(true);
    unsigned per_tick=transactions-before;
    assert(per_tick>15 && charger[0x61]<=18 && good());
    for (unsigned lands=0;lands<2;lands++) for (unsigned k=1;k<=per_tick+2;k++) {
        start();
        second(false);
        set_skin(41500);        // the FCC vote has to lower the current now
        uint64_t healthy=coral_healthy_at;
        ghost=lands;
        fail_at=transactions+k; fail_count=1;
        second(true);
        if (!good()) fprintf(stderr,"one dropped transfer %u: skin %u fcc %u\n",k,skin_error,fcc_error);
        assert(good() && coral_healthy_at>healthy && !drawn);
        assert(charger[0x61]==coral_fcc_ceiling(fcc_level,3000,4000) && adc[0x44]==1 && !adc[0x46]);
        assert(!skin_loan.active && requests<=5);
        one_blip();
    }
    // Both attempts fail, the next second works again.
    start();
    second(false);
    fail_at=transactions+1; fail_count=2;
    second(true);
    assert(skin_error==SKIN_READ && !coral_cooling_input && !reset_at);
    second(false);
    assert(good());
    second(true);
    assert(good() && !reset_at && !drawn);
    // A dead bus ends in the unchanged six second limit, with a reason.
    start();
    uint64_t healthy=coral_healthy_at;
    fail_at=transactions+1; fail_count=UINT32_MAX/2;
    for (unsigned i=0;i<12 && !reset_at;i++) second(i&1);
    assert(reset_at>=healthy+6*SECOND && reset_at<=healthy+(8+CORAL_GUARD_SHOW)*SECOND);
    assert(drawn==1 && !strcmp(coral_guard_reason,"GUARD SKIN E4"));
}

static void test_skin_states(void)
{
    // Another conversion in the same block: wait for it, never disturb it.
    for (unsigned wait=1;wait<=CORAL_SKIN_RETRY_MS;wait++) {
        start();
        adc[8]=2; busy_for=wait;
        one_blip();
    }
    start();
    adc[8]=2; busy_for=CORAL_SKIN_RETRY_MS+5;
    unsigned asked=requests;
    second(false);
    assert(skin_error==SKIN_BUSY && !coral_cooling_input && requests==asked && adc[0x44]==1);
    adc[8]=0; busy_for=0;
    second(true);
    assert(good());
    // A request that starts nothing keeps the selector on loan until the
    // next attempt has put it back.
    start();
    converts=false;
    second(false);
    assert(skin_error==SKIN_TIMEOUT && skin_loan.active && !coral_cooling_input);
    converts=true;
    second(true);
    assert(good() && adc[0x44]==1 && !skin_loan.active);
    // Never overwrite a selector that somebody else has taken meanwhile.
    start();
    converts=false;
    second(false);
    adc[0x44]=7;
    converts=true;
    asked=requests;
    for (unsigned i=0;i<12 && !reset_at;i++) second(i&1);
    assert(skin_error==SKIN_CHANGED && adc[0x44]==7 && requests==asked && reset_at);
    assert(!strcmp(coral_guard_reason,"GUARD SKIN E9"));
    // Real temperatures and impossible ones do not wait for a second look.
    start();
    set_skin(56000);
    uint64_t at=now;
    second(false);
    assert(off_at && off_at-at<10*MS);
    start();
    adc[0x50]=adc[0x51]=0;
    asked=requests;
    second(false);
    assert(skin_error==SKIN_RANGE && !coral_cooling_input && requests==asked+1);
    set_skin(35000);
    for (unsigned i=0;i<12 && !reset_at;i++) second(i&1);
    assert(reset_at && requests==asked+1);
}

static void test_fcc(void)
{
    // The state and limit registers are the last two transfers of a second.
    // Only a repeated failure may reset, and then at once.
    for (unsigned k=1;k<=2;k++) {
        start();
        second(false);
        unsigned base=transactions;
        second(true);
        unsigned n=transactions-base;
        start();
        second(false);
        fail_at=transactions+n-2+k; fail_count=UINT32_MAX/2;
        uint64_t at=now;
        second(true);
        assert(fcc_error==2 && reset_at && reset_at-at<SECOND/2+CORAL_GUARD_SHOW*SECOND);
        assert(drawn==1 && !strcmp(coral_guard_reason,"GUARD FCC E2"));
    }
}

static void test_gauge(void)
{
    // Every bus result may be a passing one. A second look settles it.
    for (unsigned code=FG_PINS;code<=FG_RANGE;code++) {
        start();
        second(false);
        gauge_n=0;
        gauge_codes[0]=code | (code==FG_RANGE ? 0x1a00 : 0);
        unsigned before=polls;
        uint64_t healthy=coral_healthy_at;
        second(true);
        assert(good() && polls==before+2 && !withdrawn && coral_healthy_at>healthy);
        assert(!(coral_battery>>56));
        one_blip();
    }
    // Two failures count. Three samples fit in the limit, so one good
    // sample after two bad ones still saves the boot.
    start();
    second(false);
    gauge_n=0;
    for (unsigned i=0;i<4;i++) gauge_codes[i]=FG_READ|0x600;
    second(true);
    assert(!coral_cooling_input && withdrawn==1 && coral_battery>>56==FG_READ);
    second(false);
    assert(!coral_cooling_input);
    second(true);
    second(false);
    assert(!coral_cooling_input && !reset_at);
    second(true);
    assert(good() && !(coral_battery>>56));
    // Persistent loss keeps the six second limit.
    start();
    uint64_t healthy=coral_healthy_at;
    gauge_n=0;
    for (unsigned i=0;i<8;i++) gauge_codes[i]=FG_BUSY;
    for (unsigned i=0;i<12 && !reset_at;i++) second(i&1);
    assert(reset_at>=healthy+6*SECOND && reset_at<=healthy+(8+CORAL_GUARD_SHOW)*SECOND);
    assert(!strcmp(coral_guard_reason,"GUARD BAT E9 D0"));
    // An impossible temperature, lost pins or missing maps are final now.
    const unsigned final[]={FG_RANGE|0x1b00,FG_RANGE|0x800,FG_RESTORE,FG_UNMAPPED};
    for (unsigned i=0;i<4;i++) {
        start();
        second(false);
        gauge_n=0;
        gauge_codes[0]=final[i];
        unsigned before=polls;
        second(true);
        assert(polls==before+1 && !coral_cooling_input && !coral_gauge_enabled);
        for (unsigned j=0;j<12 && !reset_at;j++) second(j&1);
        assert(reset_at && polls==before+1);
    }
    start();
    second(false);
    gauge_reading.centigrade100=6000;
    second(true);
    assert(off_at);
    // A publishing failure is not a bus error. Do not read twice for it.
    start();
    second(false);
    publish_ok=false;
    unsigned before=polls;
    second(true);
    assert(!coral_cooling_input && polls==before+1);
    publish_ok=true;
    second(false);
    second(true);
    assert(good());
}

static void test_tsens(void)
{
    for (unsigned ch=0;ch<28;ch++) {
        uint32_t *r=&sensor[ch/16][40+ch%16];
        start();
        *r=500;
        heal_at=now+10*MS;      // longer than the three quick readings
        one_blip();
        start();
        *r=500;                 // both attempts miss
        second(false);
        assert(!coral_cooling_input && !reset_at);
        *r|=TSENS_VALID;
        second(true);
        assert(good());
        start();
        *r=500;
        uint64_t healthy=coral_healthy_at;
        for (unsigned i=0;i<12 && !reset_at;i++) second(i&1);
        assert(reset_at>=healthy+6*SECOND && !strcmp(coral_guard_reason,"GUARD TSENS 27/28"));
        // An implausible value gets no grace.
        start();
        *r=TSENS_VALID|1600;
        uint64_t at=now;
        struct coral_tsens_scan scan;
        assert(coral_scan_tsens(&scan) && scan.count==27 && now-at<5*MS);
    }
    // 125 C elsewhere never waits for a missing neighbour.
    start();
    sensor[0][41]=TSENS_VALID|1250;
    sensor[1][43]=500;
    uint64_t at=now;
    second(false);
    assert(off_at && off_at-at<5*MS);
    start();                    // it may also appear during the wait itself
    sensor[0][41]=1250;
    sensor[0][42]=500;
    heal_at=now+10*MS;
    second(false);
    assert(off_at);
}

static void test_guard(void)
{
    char out[24];
    struct coral_guard_state s={.temperature=coral_tsens_sample(1,28,500,500),.lmh=CORAL_LMH_READY};
    coral_guard_label(out,&s); assert(!strcmp(out,"GUARD NO SAMPLES"));
    s.worker=true;
    coral_guard_label(out,&s); assert(!strcmp(out,"GUARD NO GOVERNOR"));
    s.mark=51;
    coral_guard_label(out,&s); assert(!strcmp(out,"GUARD NO GOVERNOR G5U1"));
    s.mark=0;
    s.lmh=CORAL_LMH_FREQ_CAP;
    coral_guard_label(out,&s); assert(!strcmp(out,"GUARD LMH E20"));
    s.battery=UINT64_MAX;
    coral_guard_label(out,&s); assert(!strcmp(out,"GUARD BAT E255 D65535"));
    // No panel, or no spare call: reset without a pause.
    for (unsigned i=0;i<2;i++) {
        start();
        panel=i;
        if (i) coral_guard_call=0;
        uint64_t at=now;
        coral_guard_reset("GUARD NO SAMPLES");
        assert(reset_at==at && drawn==!i);
    }
    // A busy presenter delays the drawing briefly. A second caller may not
    // draw or cut the display short, and still ends in a reset.
    start();
    coral_panel_users=1;
    uint64_t at=now;
    coral_guard_reset("GUARD CLOCK 2");
    assert(reset_at-at==50*MS+CORAL_GUARD_SHOW*SECOND && !strcmp(coral_guard_reason,"GUARD CLOCK 2"));
    reset_at=0;
    at=now;
    coral_guard_reset("GUARD NO SAMPLES");
    assert(reset_at-at==CORAL_GUARD_SHOW*SECOND && drawn==1 && !strcmp(coral_guard_reason,"GUARD CLOCK 2"));
    reset_at=0;
    coral_guard_fire(NULL,NULL);
    assert(reset_at);
    // Samples continue but the governor is gone.
    start();
    worker=false;
    for (unsigned i=0;i<12 && !reset_at;i++) second(i&1);
    worker=true;
    assert(reset_at && !strcmp(coral_guard_reason,"GUARD NO GOVERNOR"));
}

int main(void)
{
    start();
    for (unsigned i=0;i<20;i++) { second(i&1); assert(good()); }
    test_tsens();
    test_gauge();
    test_spmi();
    test_skin_states();
    test_fcc();
    test_guard();
    puts("PASS single, repeated and permanent sensor failures, immediate temperature limits, guard reset reason");
}
