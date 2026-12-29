// SPDX-License-Identifier: APSL-2.0
// The supervised part of the sensor thread. Included by coral_startup.h
// after the skin sampler and by the host model in tests/sensors.c.
#pragma once

struct coral_tsens_scan {
    int32_t tm0[16],tm1[12],hot;
    unsigned count,which;
};

// How long one failed reading may wait for the next. The last ceilings stay
// in force meanwhile. They are replaced only after both attempts.
enum { CORAL_TSENS_RETRY_MS=20, CORAL_GAUGE_RETRY_MS=20 };

static bool coral_die_off(const struct coral_tsens_scan *s)
{
    return coral_guarded && coral_die_update(0,s->tm0,s->tm1[11]).shutdown;
}

// Only mapped on verified Coral hardware. Read the TSENS 2.x measurement
// windows, never SROT, trips, interrupt status or CPU frequency controls.
// The Android thermal zones describe 16 inputs in TM0 and 12 in TM1.
// False only for a guarded shutdown temperature.
static bool coral_scan_tsens(struct coral_tsens_scan *s)
{
    uint32_t implausible=0;
    s->hot=TH_NONE;
    s->count=s->which=0;
    // Google's tsens2xxx.c takes up to three readings. Revisit only
    // missing inputs after a short pause. Require a real VALID bit even
    // if consecutive invalid samples happen to have identical values.
    // A fourth look follows a longer pause, never before a shutdown
    // temperature and not for an input that answered with nonsense.
    for (unsigned pass=0;pass<4 && s->count<28;++pass) {
        if (pass==3 && (implausible || coral_die_off(s))) break;
        if (pass) delay_for_interval(pass==3 ? CORAL_TSENS_RETRY_MS : 1,NSEC_PER_MSEC);
        for (unsigned ch=0;ch<28;++ch) {
            unsigned c=ch/16,i=ch%16;
            int32_t *t=c ? &s->tm1[i] : &s->tm0[i];
            if (pass && *t!=TH_NONE) continue;
            const volatile uint32_t *reg=(const volatile uint32_t *)(coral_tm[c]+0xa0+4*i);
            uint32_t raw=*reg;
            *t=raw==UINT32_MAX ? TH_NONE : th_tsens_tenths(raw);
            implausible&=~(1u<<ch);
            if (*t==TH_NONE) {
                if (raw!=UINT32_MAX && (raw&TSENS_VALID)) implausible|=1u<<ch;
                continue;
            }
            s->count++;
            if (*t>s->hot) {
                s->hot=*t;
                s->which=ch;
            }
        }
    }
    return !coral_die_off(s);
}

// The sampler is the sole owner of SE7. All motion on the bus ends
// before publishing data to the I/O Registry. A passing failure withdraws
// this sample after a second look. Only a final one ends the sampler.
static int coral_cell100;
static unsigned coral_cell_mv;
static bool coral_gauge_good;

static void coral_sample_gauge(void)
{
    static unsigned samples;
    if (!coral_gauge_enabled) return;
    struct coral_gauge_sample sample;
    coral_vote_lock();
    unsigned code=coral_gauge_poll(&coral_gauge,&sample);
    coral_vote_unlock();
    if (coral_gauge_transient(code,sample.detail)) {
        // The touch controller shares this lock.
        delay_for_interval(CORAL_GAUGE_RETRY_MS,NSEC_PER_MSEC);
        coral_vote_lock();
        code=coral_gauge_poll(&coral_gauge,&sample);
        coral_vote_unlock();
    }
    bool final=code && !coral_gauge_transient(code,sample.detail);
    if (coral_guarded && !code) {
        coral_cell100=sample.centigrade100;
        coral_cell_mv=sample.mv;
        if (coral_cell_trip(coral_cell100)) { coral_thermal_off(); return; }
    }
    __atomic_store_n(&coral_power,(uint64_t)power_bits<<16|(uint16_t)(code ? 0 : sample.ma),__ATOMIC_RELEASE);
    bool published=coral_gauge_publish(code==FG_OK,sample.centigrade100,
                                       sample.mv,sample.percent,sample.ma,power_bits);
    if (!code && !published) code=FG_RESTORE+1;
    coral_temp_publish(CORAL_CELL_TEMP,code==FG_OK,sample.centigrade100);
    coral_gauge_good=!code;
    if (final) coral_gauge_enabled=false;
    if (!code) ++samples;
    uint64_t record=(uint64_t)code<<56 | (uint64_t)samples<<40 |
        (uint64_t)(sample.detail&0xffffu)<<24 | (uint64_t)(sample.mv&0x1fffu)<<11 |
        (uint64_t)((int16_t)(sample.centigrade100/10)&0x7ff);
    __atomic_store_n(&coral_battery,record,__ATOMIC_RELEASE);
}

#if CORAL_DSU
// Once a second, after the TSENS scan. The battery and the first three
// skin loops run every other time.
static void coral_sensor_tick(bool battery)
{
    if (battery) coral_sample_gauge();
    bool valid=coral_gauge_good && coral_cell_mv &&
        coral_tsens_count(__atomic_load_n(&coral_temperature,__ATOMIC_ACQUIRE))==28;
    if (coral_controlled()) {
        // The skin and charge limits stay supervised while the gauge is out.
        if (coral_cell_mv)
            skin_poll(battery,coral_cell100,coral_cell_mv);
        valid=valid && !skin_error && !fcc_error && fcc_observer && fcc_control;
        __atomic_store_n(&coral_cooling_input,valid ? CORAL_INPUT_VALID|skin_flags : 0,
                         __ATOMIC_RELEASE);
    }
    if (coral_guarded && valid && battery) {
        __atomic_store_n(&coral_healthy_at,mach_absolute_time(),__ATOMIC_RELEASE);
        coral_governor_start();
    }
}

// Independent of the console and of user space. A dead sampling thread
// or incomplete set of inputs must not leave a phone running unattended.
static void coral_sensor_check(__unused thread_call_param_t a,__unused thread_call_param_t b)
{
    uint64_t last=__atomic_load_n(&coral_healthy_at,__ATOMIC_ACQUIRE);
    uint64_t worker=__atomic_load_n(&coral_governor_at,__ATOMIC_ACQUIRE);
    uint64_t now=mach_absolute_time();
    bool sampled=coral_sample_current(last ? last : coral_sensor_start,now,coral_sensor_limit);
    if (!sampled ||
        !coral_sample_current(worker ? worker : coral_sensor_start,now,coral_sensor_limit)) {
        struct coral_guard_state s={
            .mark=10*__atomic_load_n(&coral_governor_mark,__ATOMIC_ACQUIRE)+__atomic_load_n(&coral_link_mark,__ATOMIC_ACQUIRE),
            .temperature=__atomic_load_n(&coral_temperature,__ATOMIC_ACQUIRE),
            .battery=__atomic_load_n(&coral_battery,__ATOMIC_ACQUIRE),
            .skin=__atomic_load_n(&skin_reading,__ATOMIC_ACQUIRE),
            .fcc=__atomic_load_n(&fcc_status,__ATOMIC_ACQUIRE),
            .lmh=__atomic_load_n(&coral_lmh_status,__ATOMIC_ACQUIRE),.worker=sampled
        };
        char text[24];
        coral_guard_label(text,&s);
        coral_guard_reset(text);
        return;
    }
    uint64_t deadline;
    clock_interval_to_deadline(1,NSEC_PER_SEC,&deadline);
    thread_call_enter_delayed(coral_monitor,deadline);
}
#endif
