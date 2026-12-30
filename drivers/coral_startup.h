// SPDX-License-Identifier: APSL-2.0
// Coral startup console. Retire on the first compositor frame.
// Included once from bsd/dev/board/drivers.c.
#pragma once
#include <sys/param.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include <sys/proc_internal.h>
#include <sys/reason.h>
#include <sys/wait.h>
#include <kern/thread.h>
#include <kern/task.h>
#include <kern/thread_call.h>
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <mach/vm_param.h>
#include <machine/machine_routines.h>
#include <console/video_console.h>
#include "kernel.h"
#include "coral_ufs_profile.h"
#include "coral_boot_log.h"
#include "coral_return.h"
#include "coral_heartbeat.h"
#include "thermal_core.h"
#define HAKIOS_MMIO_SYNC
#include "mmio.h"
#undef HAKIOS_MMIO_SYNC
#include "coral_gauge.h"
#include "coral_hid_temp.h"
#include "coral_tsens.h"
#include "coral_thermal_guard.h"

#define WIDTH 1440u
#define HEIGHT 3040u
#include "coral_glyphs.h"

extern struct vc_info vinfo;
extern unsigned long debugger_panic_caller;
// The pinned XNU exposes this declaration to Mach and the platform expert
// only. Use its read-only mapping variant from the built-in BSD board code.
extern vm_offset_t ml_io_map_with_prot(vm_offset_t, vm_size_t, vm_prot_t);
unsigned coral_watchdog_beats(void);
uint64_t coral_watchdog_sensors(void);
const char *coral_watchdog_failure(void);
bool coral_gauge_publish(bool valid, int temperature, unsigned mv, unsigned percent, int ma, unsigned power);
void coral_temp_publish(unsigned channel, bool valid, int celsius100);
uint64_t coral_temp_activity(unsigned bank);
static LCK_GRP_DECLARE(coral_view_group,"coral-view");
static LCK_MTX_DECLARE(coral_view_lock,&coral_view_group);
static LCK_MTX_DECLARE(coral_geni_lock,&coral_view_group);
void coral_vote_lock(void);
void coral_vote_unlock(void);
void coral_vote_lock(void) { lck_mtx_lock(&coral_geni_lock); }
void coral_vote_unlock(void) { lck_mtx_unlock(&coral_geni_lock); }
bool coral_digitizer_allowed(void);
unsigned coral_touch_activity(void);
unsigned coral_keys_activity(void);
unsigned coral_fts_progress(void);
bool coral_fts_inherited(uint64_t *pins, uint32_t *vote);
static unsigned coral_listening, coral_seen, coral_misses;
static uint64_t coral_missing[CORAL_MISS_SLOTS];
static uint64_t coral_view_start;
static bool coral_cleared;
static unsigned coral_panel_users, coral_swaps;
static bool coral_graphics;
static bool coral_finished;
static uint64_t coral_sample;
static unsigned coral_exits[CORAL_EXIT_SERVICES];
static unsigned coral_setup_sample;
static unsigned coral_service_sample;
static unsigned coral_service_reads[3];
static unsigned coral_log_times[CORAL_LOG_ROLES];
static unsigned coral_attempt_times[2];
static unsigned coral_log_seen;
static vm_offset_t coral_tm[2];
static uint64_t coral_temperature;
static bool coral_sensor_thread;
static struct coral_gauge_bus coral_gauge;
static bool coral_gauge_enabled;
static uint64_t coral_battery;
static bool coral_guarded;
static uint64_t coral_healthy_at,coral_sensor_limit;
extern void psci_system_reset(void);
extern void coral_thermal_off(void);

#if CORAL_DSU
#include "coral_service_health.h"
#include "coral_bar.h"
#include "coral_return_view.h"
#if CORAL_GPU
#include "coral_gpu_view.h"
void coral_gpu_view_copy(struct coral_gpu_view *out);
void coral_gpu_heat_input(bool valid,int hottest);
void coral_gpu_skin_input(bool valid,unsigned flags,int skin,int gpu,int cpu);
void coral_gpu_exit(const char *name);
void coral_gpu_paint(void);
void coral_secure_lock(void);
void coral_secure_unlock(void);
#endif
#ifdef CORAL_DATA
#include "coral_launch.h"
#include "coral_flow.h"
#include "coral_emulation.h"
void coral_dsu_rewrites(bool *on,unsigned *groups,uint64_t *words,uint64_t *ticks);
static struct coral_launch_sample coral_launch_live,coral_launch_copy;
static uint64_t coral_launch_at;
static unsigned coral_launch_pid,coral_var_bits,coral_sb_reason;
static void coral_capture_exit(unsigned pid,bool spring);
#endif
static bool coral_bar_log;
static unsigned coral_display_events[CORAL_DISPLAY_WORDS];
static struct coral_exit_history coral_sb,coral_heat_exits,coral_dm_history,coral_pl_failures;
static uint64_t coral_service_pids,coral_clock_votes[3],coral_tm_sensor_history;
static uint64_t coral_worker_longest,coral_memory,coral_memory_range,coral_tm_transport;
extern _Atomic uint64_t ramfs_pages_in_use;
extern uint32_t memorystatus_available_pages;
_Static_assert(OS_REASON_BACKLIGHTSERVICES==CORAL_SB_BACKLIGHT,"Backlight namespace changed");
_Static_assert(OS_REASON_JETSAM==CORAL_SB_JETSAM,"Jetsam namespace changed");
static struct coral_bar_text coral_bar_latest;
static unsigned coral_plugin_exits,coral_plugin_failures;
#if defined(CORAL_NATIVE) && !defined(CORAL_BENCH)
static unsigned coral_ls_exits,coral_mi_exits;
#endif
static struct coral_temp_transfers coral_transfers;
static unsigned coral_tm_exits,coral_dm_exits,coral_dm_status,coral_tm_reason;
static uint64_t coral_tm_missing;
static struct coral_migration_trace coral_migration;
_Static_assert(OS_REASON_JETSAM==CORAL_JETSAM_NS,"Jetsam namespace changed");
extern long numvnodes;
extern int desiredvnodes;

void coral_temp_delivery(unsigned channel,bool success);
void coral_temp_delivery(unsigned channel,bool success)
{
    if (!__atomic_load_n(&coral_listening,__ATOMIC_ACQUIRE)) return;
    uint64_t ns=0;
    absolutetime_to_nanoseconds(mach_absolute_time()-coral_view_start,&ns);
    coral_track_transfer(&coral_transfers,channel,(unsigned)proc_selfpid(),
                         (unsigned)(ns/NSEC_PER_SEC),success);
}

// kcdata_iter_string checks for a terminator in this item. The pointer
// belongs to the exiting process and is consumed entirely inside the hook.
static const char *coral_exit_description(os_reason_t r,unsigned ns)
{
    if (r && r->osr_namespace==ns && r->osr_kcd_buf &&
        r->osr_bufsize && r->osr_bufsize<=OS_REASON_BUFFER_MAX_SIZE) {
        kcdata_iter_t it=kcdata_iter(r->osr_kcd_buf,r->osr_bufsize);
        if (kcdata_iter_valid(it) && kcdata_iter_type(it)==KCDATA_BUFFER_BEGIN_OS_REASON) {
            it=kcdata_iter_find_type(it,EXIT_REASON_USER_DESC);
            if (kcdata_iter_valid(it)) return kcdata_iter_string(it,0);
        }
    }
    return NULL;
}

static void coral_tm_exit(os_reason_t r,unsigned pid,unsigned seconds)
{
    uint64_t transport=coral_tm_delivery(&coral_transfers,pid,seconds);
    __atomic_store_n(&coral_tm_transport,transport,__ATOMIC_RELEASE);
    unsigned reason=CORAL_WHY_NONE;
    uint64_t missing=0;
    const char *s=coral_exit_description(r,OS_REASON_WATCHDOG);
    if (s) reason=coral_watch_context(s,(unsigned)strlen(s)+1,&missing);
    if (missing) __atomic_fetch_or(&coral_tm_sensor_history,missing,__ATOMIC_RELAXED);
    __atomic_store_n(&coral_tm_missing,missing,__ATOMIC_RELAXED);
    __atomic_store_n(&coral_tm_reason,reason,__ATOMIC_RELAXED);
    __atomic_fetch_add(&coral_tm_exits,1,__ATOMIC_RELEASE);
}
#endif

void coral_migration_signal(proc_t target,proc_t actor);
void coral_migration_signal(proc_t target,proc_t actor)
{
#if CORAL_DSU
    if (!__atomic_load_n(&coral_listening,__ATOMIC_ACQUIRE) || !coral_bar_log ||
        coral_migration_role(proc_best_name(target))==CORAL_OTHER) return;
    coral_migration_request(&coral_migration,proc_uniqueid(target),
        coral_migration_actor(actor ? proc_best_name(actor) : NULL),
        actor ? (unsigned)proc_getpid(actor) : 0);
#else
    (void)target; (void)actor;
#endif
}

#if CORAL_DSU
static unsigned coral_record_exit(struct coral_exit_history *history,proc_t proc,int rv)
{
    os_reason_t r=proc->p_exit_reason;
    const char *s=coral_exit_description(r,OS_REASON_BACKLIGHTSERVICES);
    unsigned status=WIFSIGNALED(rv) ? 256u|(unsigned)WTERMSIG(rv) : (unsigned)WEXITSTATUS(rv);
    uint64_t ns=0;
    absolutetime_to_nanoseconds(mach_absolute_time()-coral_view_start,&ns);
    unsigned seconds=(unsigned)(ns/NSEC_PER_SEC);
    coral_save_exit(history,coral_exit_record((unsigned)proc_getpid(proc),status,
        r ? r->osr_namespace : 0,r ? r->osr_code : 0,s,s ? strlen(s) : 0,seconds));
    return seconds;
}
#endif

void coral_process_exit(proc_t proc,int rv);
void coral_process_exit(proc_t proc,int rv)
{
#if CORAL_DSU
#if CORAL_GPU
    coral_gpu_exit(proc_best_name(proc));
#endif
    if (!__atomic_load_n(&coral_listening,__ATOMIC_ACQUIRE)) return;
    const char *name=proc_best_name(proc);
#ifdef CORAL_DATA
    coral_flow_detach((unsigned)proc_pid(proc));
    if (!strcmp(name,"SpringBoard")) {
        const char *s=coral_exit_description(proc->p_exit_reason,OS_REASON_WATCHDOG);
        uint64_t missing=0;
        unsigned reason=s ? coral_watch_context(s,(unsigned)strlen(s)+1,&missing) : CORAL_WHY_NONE;
        unsigned empty=0;
        __atomic_compare_exchange_n(&coral_sb_reason,&empty,((unsigned)proc_pid(proc)<<8)|reason,
                                     false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
        coral_capture_exit((unsigned)proc_pid(proc),true);
    } else if (coral_plugin_task(name) && (!WIFEXITED(rv) || WEXITSTATUS(rv))) {
        coral_capture_exit((unsigned)proc_pid(proc),false);
    }
#endif
#if defined(CORAL_NATIVE) && !defined(CORAL_BENCH)
    if (coral_bar_log) {
        unsigned role=coral_server_role(name);
        if (role==CORAL_LS) __atomic_fetch_add(&coral_ls_exits,1,__ATOMIC_RELAXED);
        if (role==CORAL_MI) __atomic_fetch_add(&coral_mi_exits,1,__ATOMIC_RELAXED);
    }
#endif
    if (coral_bar_log && WIFSIGNALED(rv) && WTERMSIG(rv)==SIGKILL) {
        unsigned role=coral_migration_role(name);
        if (role!=CORAL_OTHER) {
            os_reason_t reason=proc->p_exit_reason;
            coral_migration_commit(&coral_migration,role,proc_uniqueid(proc),(unsigned)proc_getpid(proc),
                reason ? reason->osr_namespace : 0,
                reason && reason->osr_namespace==OS_REASON_JETSAM ? reason->osr_code : 0);
        }
    }
    if (!strcmp(name,"SpringBoard")) {
        coral_record_exit(&coral_sb,proc,rv);
    } else if (!strcmp(name,"thermalmonitord")) {
        unsigned sec=coral_record_exit(&coral_heat_exits,proc,rv);
        coral_tm_exit(proc->p_exit_reason,(unsigned)proc_getpid(proc),sec);
    } else if (coral_setup_task(name)==1) {
        coral_record_exit(&coral_dm_history,proc,rv);
        unsigned status=WIFSIGNALED(rv) ? 256u|(unsigned)WTERMSIG(rv) : (unsigned)WEXITSTATUS(rv);
        __atomic_store_n(&coral_dm_status,status,__ATOMIC_RELAXED);
        __atomic_fetch_add(&coral_dm_exits,1,__ATOMIC_RELEASE);
    } else if (coral_bar_log && coral_plugin_task(name)) {
        if (!WIFEXITED(rv) || WEXITSTATUS(rv)) {
            coral_record_exit(&coral_pl_failures,proc,rv);
            __atomic_fetch_add(&coral_plugin_failures,1,__ATOMIC_RELAXED);
        }
        __atomic_fetch_add(&coral_plugin_exits,1,__ATOMIC_RELEASE);
    }
#else
    (void)proc; (void)rv;
#endif
}

#if CORAL_DSU
#include "coral_clock_control.h"
#include "coral_quiet.h"
static const volatile uint32_t *coral_osm_base;
static volatile uint32_t *coral_clock_domains[CORAL_OSM_GROUPS];
static struct coral_steps coral_clock_steps[CORAL_OSM_GROUPS];
static unsigned coral_clock_mode,coral_reductions,coral_input_drops,coral_peak_channel;
#include "coral_l3.h"
static struct coral_l3 coral_l3;             // Only the governor writes it once that runs
static struct coral_osm_sample coral_osm_samples[CORAL_OSM_GROUPS];
static uint32_t coral_osm_mhz[CORAL_OSM_GROUPS];
void coral_clock_snapshot(uint32_t out[CORAL_OSM_GROUPS]);
void coral_clock_snapshot(uint32_t out[CORAL_OSM_GROUPS])
{
    for (unsigned i=0;i<CORAL_OSM_GROUPS;++i)
        out[i]=__atomic_load_n(&coral_osm_mhz[i],__ATOMIC_ACQUIRE);
}
static uint64_t coral_sensor_start;
static thread_call_t coral_monitor;
#include "coral_guard_reset.h"
#include "coral_skin_adc.h"
#include <kern/processor.h>
#include "coral_lmh_smc.h"
#include "coral_governor.h"

// The best of three walks through 1 MiB, in tenths of a nanosecond a line.
static unsigned coral_l3_tenths(const uint32_t *lines)
{
    uint64_t best=UINT64_MAX;
    unsigned at=0;
    for (unsigned i=0;i<3;i++) {
        uint64_t from=mach_absolute_time(),ns;
        at=coral_l3_walk(lines,at,CORAL_L3_LINES);
        absolutetime_to_nanoseconds(mach_absolute_time()-from,&ns);
        if (ns<best) best=ns;
    }
    return (unsigned)(best*10/CORAL_L3_LINES);
}
static void coral_l3_begin(void)
{
    volatile uint32_t *base=(volatile uint32_t *)ml_io_map_with_prot(
        CORAL_L3_FIRST,CORAL_L3_SPAN,VM_PROT_READ|VM_PROT_WRITE);
    if (!coral_l3_init(&coral_l3,base)) {
        printf("CORAL L3 stays as the bootloader left it: %#x, request %u\n",base ? base[0] : 0,
               base ? base[CORAL_OSM_REQUEST/4] : 0);
        return;
    }
    unsigned left=coral_l3_mhz(&coral_l3),top=(coral_l3.khz[coral_l3.count-1]+500)/1000,before=0,after=0;
    uint32_t *lines=kalloc_data(CORAL_L3_LINES*64,Z_WAITOK);
    if (lines) {
        coral_l3_chain(lines);
        before=coral_l3_tenths(lines);
        (void)coral_l3_vote(&coral_l3,top,0);
        delay(300);
        after=coral_l3_tenths(lines);
        kfree_data(lines,CORAL_L3_LINES*64);
    }
    printf("CORAL L3 %u steps up to %u MHz. The bootloader left it at %u: %u.%u ns a line, %u.%u at %u\n",
           coral_l3.count,top,left,before/10,before%10,after/10,after%10,coral_l3_mhz(&coral_l3));
}

#include "coral_cache.h"
static struct coral_cache coral_cache;
static void coral_cache_pause(void) { delay(1); }
// phone-usb cache N: 0 off, 1 on, 2 only looks. Each says how long a line of 4 MiB takes.
bool coral_cache_run(unsigned what);
bool coral_cache_run(unsigned what)
{
    static int busy;
    if (what>2 || !coral_cache.base || __atomic_exchange_n(&busy,1,__ATOMIC_ACQUIRE)) return false;
    bool ok=what==2 || coral_cache_turn(&coral_cache,what,coral_cache_pause);
    uint64_t best=UINT64_MAX;
    uint32_t *lines=kalloc_data(CORAL_CACHE_LINES*64,Z_WAITOK);
    if (lines) {
        unsigned at=0;
        for (unsigned i=0;i<CORAL_CACHE_LINES;i++) lines[i*16]=coral_cache_next(i);
        for (unsigned i=0;i<4;i++) {
            uint64_t from=mach_absolute_time(),ns;
            at=coral_cache_walk(lines,at,CORAL_CACHE_LINES);
            absolutetime_to_nanoseconds(mach_absolute_time()-from,&ns);
            if (ns<best) best=ns;
        }
        kfree_data(lines,CORAL_CACHE_LINES*64);
        best=best*10/CORAL_CACHE_LINES;
    }
    printf("CORAL CACHE before the RAM: the processors' part is %s%s, %llu.%llu ns a line of 4 MiB\n",
           coral_cache_is_on(&coral_cache) ? "on" : "off",ok ? "" : ", NOT AS ASKED",lines ? best/10 : 0,lines ? best%10 : 0);
    __atomic_store_n(&busy,0,__ATOMIC_RELEASE);
    return ok;
}
static void coral_cache_begin(void)
{
    volatile uint32_t *all=(volatile uint32_t *)ml_io_map_with_prot(CORAL_CACHE_FIRST,CORAL_CACHE_SPAN,VM_PROT_READ|VM_PROT_WRITE);
    const volatile uint32_t *bank=(const volatile uint32_t *)ml_io_map_with_prot(CORAL_CACHE_BANK,CORAL_CACHE_SPAN,VM_PROT_READ);
    bool known=coral_cache_init(&coral_cache,all,bank);
    printf("CORAL CACHE version %#x, %u banks%s\n",coral_cache.version,bank ? bank[CORAL_CACHE_COUNT/4]>>28 : 0,
           known ? "" : ": NOT THE ONE WE KNOW, left alone");
    if (!known) return;
    (void)coral_cache_run(2);
    (void)coral_cache_run(1);
}

// Read one counter per CPU group, separately from any request changes.
// A request is a table selection, not evidence of the achieved rate.
static void coral_sample_clocks(void)
{
    if (!coral_osm_base) return;
    for (unsigned i=0;i<CORAL_OSM_GROUPS;++i) {
        const volatile uint32_t *base=coral_osm_group(coral_osm_base,i);
        unsigned target=coral_osm_requested(base);
        if (!target) {
            coral_osm_samples[i].when=0;
            __atomic_store_n(&coral_osm_mhz[i],0,__ATOMIC_RELEASE);
            continue;
        }
        if (coral_controlled() && coral_clock_steps[i].count) {
            unsigned max_khz=coral_rates[i][coral_clock_steps[i].count-1];
            coral_count_vote(&coral_clock_votes[i],target,(max_khz+500)/1000);
        }
        uint32_t cycles=base[CORAL_OSM_CYCLES/4];
        uint64_t ns=0;
        absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
        coral_osm_rate(&coral_osm_samples[i],cycles,ns);
        __atomic_store_n(&coral_osm_mhz[i],target|(coral_osm_samples[i].peak<<16),__ATOMIC_RELEASE);
    }
}

#endif

bool coral_digitizer_allowed(void)
{
    return !CONFIG_VIRTIO_BLK && coral_sensor_thread && coral_tm[0] && coral_tm[1] &&
        coral_gauge.gcc && coral_gauge.south && coral_gauge.se7;
}

void coral_startup_line(const char *line);
void coral_startup_miss(uint64_t block);
void coral_startup_close(void);
bool coral_present_begin(void);
bool coral_trial_finished(void);
void coral_present_done(void);
bool coral_startup_end(bool timer, const char *log, const struct coral_return_info *info);
bool coral_history_available(void);
void coral_history_page(unsigned page);
static void coral_summary(volatile uint32_t *fb, bool expanded);
#if CORAL_DSU
static void coral_ufs_end(volatile uint32_t *fb,bool timer,const char *reason,
                          const char *log,const struct coral_return_info *info);
#endif

// Called only for the two numeric Firehose preference IDs. No arguments,
// ports, log contents or other message data cross this boundary.
void coral_logging_attempt(void);
void coral_logging_attempt(void)
{
    if (!__atomic_load_n(&coral_listening,__ATOMIC_ACQUIRE) || !coral_tm[0]) return;
    if (__atomic_load_n(&coral_attempt_times[CORAL_LOG_BB],__ATOMIC_RELAXED) &&
        __atomic_load_n(&coral_attempt_times[CORAL_LOG_SB],__ATOMIC_RELAXED)) return;
    proc_t proc=current_proc();
    if (!proc) return;
    const char *name=proc_best_name(proc);
    if (!name) return;
    unsigned role;
    if (!strcmp(name,"backboardd")) role=CORAL_LOG_BB;
    else if (!strcmp(name,"SpringBoard")) role=CORAL_LOG_SB;
    else return;
    uint64_t ns=0;
    absolutetime_to_nanoseconds(mach_absolute_time()-coral_view_start,&ns);
    unsigned empty=0;
    __atomic_compare_exchange_n(&coral_attempt_times[role],&empty,(unsigned)(ns/NSEC_PER_SEC)+1,
                                false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}

void coral_logging_time(bool reply, bool outgoing);
void coral_logging_time(bool reply, bool outgoing)
{
    if (!__atomic_load_n(&coral_listening,__ATOMIC_ACQUIRE) || !coral_tm[0]) return;
    // Record whether the IDs are observed at all, even if neither UI
    // process has made its call. Do not retain the other callers' names.
    unsigned bit=1u<<((reply ? 2 : 0)+(outgoing ? 0 : 1));
    if (!(__atomic_load_n(&coral_log_seen,__ATOMIC_RELAXED)&bit))
        __atomic_fetch_or(&coral_log_seen,bit,__ATOMIC_RELAXED);
    if (!coral_log_pending(coral_log_times,reply,outgoing)) return;
    proc_t proc=current_proc();
    if (!proc) return;
    uint64_t ns=0;
    absolutetime_to_nanoseconds(mach_absolute_time()-coral_view_start,&ns);
    coral_log_sample(coral_log_times,proc_best_name(proc),reply,outgoing,(unsigned)(ns/NSEC_PER_SEC));
}

void coral_startup_line(const char *line)
{
    if (!__atomic_load_n(&coral_listening,__ATOMIC_RELAXED)) return;
#ifdef CORAL_DATA
    if (!strncmp(line,"CORAL VAR ",10) && strlen(line)==14) {
        unsigned value=1;
        for (unsigned i=10;i<14;i++) {
            if (line[i]<'0' || line[i]>'3') return;
            value=value*4+(unsigned)(line[i]-'0');
        }
        __atomic_store_n(&coral_var_bits,value,__ATOMIC_RELEASE);
        return;
    }
#endif
    coral_note_exit(coral_exits,line);
    unsigned event=coral_boot_event_for(line);
    if (event) __atomic_fetch_or(&coral_seen,event,__ATOMIC_RELEASE);
}

void coral_startup_miss(uint64_t block)
{
    if (!__atomic_load_n(&coral_listening,__ATOMIC_RELAXED)) return;
    proc_t p=current_proc();
    if (p) coral_note_service_read(coral_service_reads,proc_best_name(p),block);
    coral_note_miss(coral_missing,block);
    __atomic_fetch_add(&coral_misses,1,__ATOMIC_RELEASE);
}

#include "coral_sensor_poll.h"

static void coral_sample_temperature(void)
{
    if (!coral_tm[0] || !coral_tm[1]) return;
    struct coral_tsens_scan scan;
    if (!coral_scan_tsens(&scan)) { coral_thermal_off(); return; }
    const int32_t *tm0=scan.tm0,*tm1=scan.tm1,hot=scan.hot;
    const unsigned count=scan.count,which=scan.which;
    // One writer. The panic path only loads the last completed sample.
    static int32_t peak=TH_NONE;
    if (hot>peak) {
        peak=hot;
#if CORAL_DSU
        __atomic_store_n(&coral_peak_channel,which,__ATOMIC_RELEASE);
#else
        (void)which;
#endif
    }
    // Upper 16 bits are a sample sequence, independent of the console.
    static uint16_t sequence;
    uint64_t v=coral_tsens_sample(++sequence,(uint16_t)count,(int16_t)peak,(int16_t)hot);
    __atomic_store_n(&coral_temperature,v,__ATOMIC_RELEASE);
    for (unsigned ch=0; ch<CORAL_CELL_TEMP; ++ch) {
        int temp=0;
        bool valid=coral_cluster_celsius100(tm0,ch,&temp);
        coral_temp_publish(ch,valid,temp);
    }
    for (unsigned ch=CORAL_GPU0_AVG; ch<CORAL_DOMAIN_FIRST; ++ch) {
        int temp=0;
        bool valid=coral_accel_celsius100(tm0,tm1,ch,&temp);
        coral_temp_publish(ch,valid,temp);
    }
    if (coral_guarded) for (unsigned ch=CORAL_DOMAIN_FIRST; ch<CORAL_TEMP_COUNT; ++ch) {
        int temp=0;
        bool valid=coral_domain_celsius100(tm0,tm1,ch,&temp);
        coral_temp_publish(ch,valid,temp);
    }
}

static void coral_temperature_row(volatile uint32_t *fb)
{
    if (!coral_tm[0] || !coral_tm[1]) return;
    uint64_t v=__atomic_load_n(&coral_temperature,__ATOMIC_ACQUIRE);
    unsigned count=coral_tsens_count(v);
    char line[40];
    if (count) snprintf(line,sizeof(line),"TSENS %u NOW %d MAX %d",
                        count,coral_tsens_now(v),coral_tsens_peak(v));
    else snprintf(line,sizeof(line),"TSENS NO SAMPLE");
#if CORAL_DSU
    if (count && coral_controlled() && coral_tsens_now(v)>=0) {
        unsigned drops=__atomic_load_n(&coral_reductions,__ATOMIC_RELAXED);
        unsigned faults=__atomic_load_n(&coral_input_drops,__ATOMIC_RELAXED);
        unsigned src=__atomic_load_n(&coral_peak_channel,__ATOMIC_ACQUIRE);
        unsigned now=coral_tsens_now(v),peak=coral_tsens_peak(v);
        snprintf(line,sizeof(line),"TS%u %u.%uC MAX%u.%u %c%u H%u F%u",count,now/10,now%10,
            peak/10,peak%10,src<16?'A':'B',src%16,drops,faults);
    } else if (count && coral_clock_mode>=10)
        snprintf(line,sizeof(line),"TS%u NOW %d MAX %d E%u",count,
            coral_tsens_now(v),coral_tsens_peak(v),coral_clock_mode-10);
#endif
    fill(fb,SIDE,52,WIDTH-2*SIDE,60,DARK);
    label(fb,SIDE,55,strlen(line)>29 ? 6 : 7,count ? WHITE : AMBER,line);
}

static void coral_gauge_row(volatile uint32_t *fb, unsigned y)
{
    uint64_t record=__atomic_load_n(&coral_battery,__ATOMIC_ACQUIRE);
    if (!record) return;
    unsigned code=(unsigned)(record>>56), samples=(unsigned)(record>>40)&65535;
    char line[40];
    if (code) snprintf(line,sizeof(line),"BAT ERR %u D %u N %u",code,
                       (unsigned)(record>>24)&65535,samples);
#if CORAL_DSU
    else if (coral_guarded) snprintf(line,sizeof(line),"BAT %u.%uC MV %u N %u",
        (unsigned)(record&2047)/10,(unsigned)(record&2047)%10,(unsigned)(record>>11)&8191,samples);
#endif
    else snprintf(line,sizeof(line),"BAT %d MV %u N %u",(int)((record&2047)^1024)-1024,
                  (unsigned)(record>>11)&8191,samples);
    fill(fb,SIDE,y,WIDTH-2*SIDE,75,DARK);
    label(fb,SIDE,y,8,code ? AMBER : MINT,line);
}

static bool coral_panel_ready(void)
{
    return vinfo.v_baseaddr && vinfo.v_physaddr==0x9c400000 &&
           vinfo.v_width==WIDTH && vinfo.v_height==HEIGHT &&
           vinfo.v_depth==32 && vinfo.v_rowbytes==WIDTH*4;
}

// This band stays inside the live camera preview even when its filmstrip
// obscures the title. It is clear of both the current PIDs and the log flags.
static void coral_reason(volatile uint32_t *fb, const char *reason, uint32_t ink)
{
    fill(fb,0,1280,WIDTH,90,DARK);
    label(fb,SIDE,1290,10,ink,reason);
}

// Once the six text fields fill, replace the early milestone rows with
// the complete list of observed page numbers. Keep the PIDs and reason.
static bool coral_miss_grid(volatile uint32_t *fb, bool expanded)
{
    if (!__atomic_load_n(&coral_missing[CORAL_MISS_LABELS],__ATOMIC_ACQUIRE)) return false;
    unsigned count=expanded ? CORAL_MISS_SLOTS : CORAL_MISS_PREVIEW;
    fill(fb,80,600,1280,20,WHITE);
    fill(fb,80,620+10*count,1280,20,WHITE);
    for (unsigned i=0; i<count; i++) {
        unsigned x=80+640*(i%2), y=620+20*(i/2);
        uint64_t id=__atomic_load_n(&coral_missing[i],__ATOMIC_ACQUIRE);
        uint32_t word=coral_miss_word(id,i);
        fill(fb,x,y,20,20,WHITE);
        for (unsigned bit=0; bit<30; bit++)
            fill(fb,x+20+bit*20,y,20,20,(word & (1u<<(29-bit))) ? WHITE : DARK);
        fill(fb,x+620,y,20,20,WHITE);
    }
    return true;
}

// A panic can run with the other processors stopped. No locks, allocation
// or console services here. Never touch a surface owned by the compositor.
#if CORAL_DSU
static void coral_scan_leave(void);
#endif
static bool coral_draw_exit(bool timer, const char *log, const struct coral_return_info *info)
{
    if (!__atomic_exchange_n(&coral_listening,0,__ATOMIC_ACQ_REL) ||
        !__atomic_load_n(&coral_cleared,__ATOMIC_ACQUIRE) ||
        !coral_panel_ready() || !coral_panel_finish(&coral_panel_users)) return false;
#if CORAL_DSU
    coral_scan_leave();
#endif
    volatile uint32_t *fb=(volatile uint32_t *)vinfo.v_baseaddr;
    size_t length=info ? info->text : 0;
    const char *reason=coral_final_label(timer,log,length,info && info->panic,coral_watchdog_failure());
    const char *shutdown=coral_shutdown_label(__atomic_load_n(&coral_seen,__ATOMIC_ACQUIRE));
    if (shutdown && !strcmp(reason,"XNU RETURN")) reason=shutdown;
#if CORAL_DSU
    const char *guard=__atomic_load_n(&coral_guard_reason,__ATOMIC_ACQUIRE);
    if (guard) reason=guard;
#endif
#if CORAL_DSU
    // The old decoder relies on fixed page-grid positions for sparse images.
    if (!__atomic_load_n(&coral_misses,__ATOMIC_ACQUIRE)) {
        coral_ufs_end(fb,timer,reason,log,info);
        return true;
    }
#endif
    bool expanded=__atomic_load_n(&coral_missing[CORAL_MISS_PREVIEW],__ATOMIC_ACQUIRE)!=0;
    // Even if the compositor never drew, a panic or a board sensor
    // trial needs the full exit fields. Preserve the timed VM test card.
    if (!timer || coral_tm[0] || expanded ||
        __atomic_load_n(&coral_graphics,__ATOMIC_ACQUIRE)) {
        coral_summary(fb,expanded);
        if (shutdown && strcmp(reason,shutdown)) {
            if (!expanded) fill(fb,0,390,WIDTH,90,DARK);
            label(fb,SIDE,expanded ? 2070 : 395,8,AMBER,shutdown);
        }
    }
    if (expanded) label(fb,SIDE,395,9,timer ? MINT : AMBER,reason);
    else coral_reason(fb,reason,timer ? MINT : AMBER);
    coral_temperature_row(fb);
    coral_miss_grid(fb,expanded);
    uint64_t missing=coral_watchdog_sensors();
    char sensors[32];
    coral_sensor_label(missing,sensors);
    if (sensors[0]) label(fb,SIDE,2900,strlen(sensors)>25 ? 6 : 8,AMBER,sensors);
    if (!timer && length && coral_span_has(log,length,"panic(cpu ")) {
        char site[CORAL_SITE_LENGTH], pid[16], name[17];
        if (coral_panic_site(log,length,site))
            label(fb,SIDE,2570,strlen(site)>22 ? 7 : 9,AMBER,site);
        else if (coral_panic_index(vm_kernel_stext,vm_kernel_etext,debugger_panic_caller,site))
            label(fb,SIDE,2570,10,AMBER,site);
        if (coral_panic_task(log,length,pid,name)) {
            label(fb,SIDE,2680,10,AMBER,pid);
            label(fb,SIDE,2790,10,AMBER,name);
            if (!strcmp(pid,"TASK PID 1") && !strcmp(name,"LAUNCHD") &&
                !strcmp(reason,"USERSPACE PANIC")) {
                unsigned hint=coral_launchd_hint(log,length);
                char row[20];
                snprintf(row,sizeof(row),"U%u %04X",hint>>16,hint&0xffff);
                label(fb,SIDE+660,2790,8,WHITE,row);
            }
        }
    }
    // A thermal report already identifies the panic site. Keep the
    // task PID and use the two other lines for measurements and the
    // full allowlisted bitset, including names past the fifth label.
    if (!strcmp(reason,"PANIC WD THERMAL")) {
        coral_gauge_row(fb,2570);
        if (missing) {
            char mask[20]="ID ";
            for (unsigned i=0; i<16; i++)
                mask[3+i]="0123456789ABCDEF"[(missing>>(60-4*i))&15];
            fill(fb,SIDE,2790,WIDTH-2*SIDE,78,DARK);
            label(fb,SIDE,2790,10,WHITE,mask);
        }
    } else if (!sensors[0]) coral_gauge_row(fb,2900);
    // A task label at x=110 spans at most 15 characters at scale 10.
    unsigned setup=__atomic_load_n(&coral_setup_sample,__ATOMIC_ACQUIRE);
    char state[12];
    coral_setup_label(setup,state);
    label(fb,SIDE+900,2680,6,WHITE,state);
    return true;
}

bool coral_startup_end(bool timer, const char *log, const struct coral_return_info *info)
{
    if (timer) __atomic_store_n(&coral_finished,true,__ATOMIC_RELEASE);
    return coral_draw_exit(timer,log,info);
}

bool coral_trial_finished(void)
{
    return __atomic_load_n(&coral_finished,__ATOMIC_ACQUIRE);
}

#if CORAL_GPU
// Two rows at most. The second is the number behind a failed step.
static void coral_gpu_rows(volatile uint32_t *fb,unsigned y)
{
    struct coral_gpu_view v={0};
    char line[CORAL_GPU_LINE];
    coral_gpu_view_copy(&v);
    bool warn=coral_gpu_line(line,&v);
    if (!line[0]) return;
    fill(fb,SIDE,y,WIDTH-2*SIDE,56,DARK);
    label(fb,SIDE,y,8,warn ? AMBER : MINT,line);
    coral_gpu_detail(line,&v);
    if (!line[0]) return;
    fill(fb,SIDE,y+64,WIDTH-2*SIDE,42,DARK);
    label(fb,SIDE,y+64,6,AMBER,line);
}

// The step is on the panel before its first register access. Until the live
// view has taken over, XNU's own text console shows the printed line.
void coral_gpu_paint(void)
{
    if (!__atomic_load_n(&coral_cleared,__ATOMIC_ACQUIRE)) return;
    lck_mtx_lock(&coral_view_lock);
    if (__atomic_load_n(&coral_listening,__ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&coral_graphics,__ATOMIC_ACQUIRE) &&
        coral_panel_ready() && coral_panel_enter(&coral_panel_users)) {
        coral_gpu_rows((volatile uint32_t *)vinfo.v_baseaddr,CORAL_GPU_ROW);
        __asm__ volatile("dsb sy" ::: "memory");
        coral_panel_leave(&coral_panel_users);
    }
    lck_mtx_unlock(&coral_view_lock);
}

// Over the finished copy of a frame, for a minute after Metal was withdrawn.
static void coral_gpu_notice(void)
{
    struct coral_gpu_view v={0};
    coral_gpu_view_copy(&v);
    if (v.withdrawn_at && v.now-v.withdrawn_at<CORAL_GPU_NOTICE_MS && coral_panel_ready())
        coral_gpu_rows((volatile uint32_t *)vinfo.v_baseaddr,280);
}
#endif

// From the presenter only.
extern uint64_t coral_frame_at;
void coral_present_taken(void);
void coral_present_drawing(void);
#if CORAL_METER
#include "coral_meter.h"
uint32_t coral_ram_state(void);
extern unsigned coral_gpu_busy;
static struct coral_meter coral_frames;
static struct coral_meter_view coral_meter_now(void);
static uint64_t coral_us(void)
{
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
    return ns/1000;
}
void coral_present_taken(void) { coral_frames.taken=coral_us(); }
void coral_present_drawing(void) { coral_frames.drawing=coral_us(); }
static void coral_meter_draw(void)
{
    enum { LEFT=300, TOP=12, ACROSS=840, DOWN=141 };    // 27 characters of 30
    char a[CORAL_METER_LINE],b[CORAL_METER_LINE],c[CORAL_METER_LINE];
    struct coral_meter_view v=coral_meter_now();
    coral_meter_text(a,b,&coral_frames,&v);
    coral_meter_power(c,&v);
    volatile uint32_t *fb=(volatile uint32_t *)vinfo.v_baseaddr;
    fill(fb,LEFT,TOP,ACROSS,DOWN,DARK);
    label(fb,LEFT+10,TOP+8,5,MINT,a);
    label(fb,LEFT+10,TOP+53,5,WHITE,b);
    label(fb,LEFT+10,TOP+98,5,WHITE,c);
}
#else
void coral_present_taken(void) {}
void coral_present_drawing(void) {}
#endif
#if CORAL_DSU
#include "coral_scan_service.h"
#if CORAL_METER || CORAL_USB
#include "coral_meter.h"
uint32_t coral_ram_state(void);
extern unsigned coral_gpu_busy;
#if !CORAL_USB
static unsigned coral_usb_code=1;
#else
static unsigned coral_usb_code;
#endif
static struct coral_meter_view coral_meter_now(void)
{
    uint64_t skin=__atomic_load_n(&skin_reading,__ATOMIC_RELAXED);
    uint64_t power=__atomic_load_n(&coral_power,__ATOMIC_ACQUIRE);
    struct coral_meter_view v={.ram=coral_ram_state(),.l3=coral_l3_mhz(&coral_l3),.skin=(int)(skin&16383)/100,.hz=coral_panel_hz(),
        .panel=__atomic_load_n(&coral_panel_code,__ATOMIC_ACQUIRE),.ma=(int16_t)power,.charge=(unsigned)(power>>16),
        .usb=__atomic_load_n(&coral_usb_code,__ATOMIC_ACQUIRE)};
#if CORAL_GPU
    struct coral_gpu_view g={0};
    coral_gpu_view_copy(&g);
    v.mhz=g.mhz;
    v.busy=__atomic_load_n(&coral_gpu_busy,__ATOMIC_RELAXED);
#endif
    return v;
}
#endif
// Waiting for the panel to take the last frame is neither the GPU's time nor
// the copy's.
static void coral_panel_waited(uint64_t us)
{
#if CORAL_METER
    coral_frames.taken+=us;
    coral_frames.drawing+=us;
#else
    (void)us;
#endif
}
static void coral_scan_overlay(volatile uint32_t *fb,unsigned across)
{
#if CORAL_METER
    // The cable's status has the same three lines. coral_lines=1 shows them here.
    static int lines=-1;
    if (lines<0 && !PE_parse_boot_argn("coral_lines",&lines,sizeof(lines))) lines=0;
    enum { LEFT=168, ACROSS=492, DOWN=84, SIZE=3 };     // The iPhone 11's notch, 27 characters of 18
    char a[CORAL_METER_LINE],b[CORAL_METER_LINE],c[CORAL_METER_LINE];
    struct coral_meter_view v=coral_meter_now();
    coral_meter_text(a,b,&coral_frames,&v);
    coral_meter_power(c,&v);
    if (lines>0) {
        coral_ink(fb,across,LEFT,0,ACROSS,DOWN,DARK);
        coral_print(fb,across,LEFT+4,6,SIZE,MINT,a);
        coral_print(fb,across,LEFT+4,32,SIZE,WHITE,b);
        coral_print(fb,across,LEFT+4,58,SIZE,WHITE,c);
    }
#endif
#if CORAL_GPU
    // Metal went away in the last minute.
    struct coral_gpu_view g={0};
    char line[CORAL_GPU_LINE];
    coral_gpu_view_copy(&g);
    if (g.withdrawn_at && g.now-g.withdrawn_at<CORAL_GPU_NOTICE_MS && coral_gpu_line(line,&g)) {
        coral_ink(fb,across,60,170,700,40,DARK);
        coral_print(fb,across,70,180,3,AMBER,line);
    }
#endif
    (void)fb; (void)across;
}
#if CORAL_USB
static int coral_status_text(char *out,size_t room)
{
    char a[CORAL_METER_LINE]="",b[CORAL_METER_LINE],c[CORAL_METER_LINE];
    struct coral_meter none={0};
    struct coral_meter_view v=coral_meter_now();
#if CORAL_METER
    coral_meter_text(a,b,&coral_frames,&v);
#endif
    if (!a[0]) coral_meter_text(a,b,&none,&v);
    coral_meter_power(c,&v);
    uint64_t cell=__atomic_load_n(&coral_battery,__ATOMIC_ACQUIRE);
    return snprintf(out,room,"up %llu s\n%s\n%s\n%s\nbattery %u mV\nswaps %u, not taken in time %u\nlight %d of 1023, app boosts %u, rate changes %u\n",panel_now()/1000000000,
        a,b,c,(unsigned)(cell>>11)&0x1fff,__atomic_load_n(&coral_swaps,__ATOMIC_RELAXED),coral_panel.late,
        (int)__atomic_load_n(&coral_light_raw,__ATOMIC_RELAXED),__atomic_load_n(&coral_app_count,__ATOMIC_RELAXED),
        __atomic_load_n(&coral_rate_changes,__ATOMIC_RELAXED));
}
#include "coral_usb_service.h"
#endif
#endif

bool coral_present_begin(void)
{
    return coral_panel_enter(&coral_panel_users);
}

void coral_present_done(void)
{
    if (__atomic_load_n(&coral_graphics,__ATOMIC_ACQUIRE)) {
        __atomic_fetch_add(&coral_swaps,1,__ATOMIC_RELAXED);
        uint64_t shown;
        absolutetime_to_nanoseconds(mach_absolute_time(),&shown);
        __atomic_store_n(&coral_frame_at,shown/NSEC_PER_MSEC,__ATOMIC_RELAXED);
#if CORAL_DSU
        coral_rate_frame(shown);
#endif
#if CORAL_METER
        coral_meter_frame(&coral_frames,shown/1000);
        if (coral_panel_ready() && !coral_panel.on) coral_meter_draw();
#endif
#if CORAL_DSU
        // One presenter owns the panel through coral_panel_leave(). Never
        // block it on the process sampler or acquire a storage lock here.
        static bool retired;
        if (coral_bar_log && !retired && !coral_panel.on && __atomic_load_n(&coral_listening,__ATOMIC_ACQUIRE) &&
            coral_panel_ready() && lck_mtx_try_lock(&coral_view_lock)) {
            struct coral_bar_text sample=coral_bar_latest;
            lck_mtx_unlock(&coral_view_lock);
            if (!coral_bar_draw((volatile uint32_t *)vinfo.v_baseaddr,&sample))
                retired=true;
#if CORAL_GPU
            else coral_gpu_rows((volatile uint32_t *)vinfo.v_baseaddr,280);
#endif
        }
#if CORAL_GPU
        if (!coral_panel.on) coral_gpu_notice();
#endif
#endif
    }
    coral_panel_leave(&coral_panel_users);
}

// Retire the console on the first IOSurface. Continue collecting counters
// in memory. Only a terminal reset can take back an idle panel.
void coral_startup_close(void)
{
    if (!__atomic_load_n(&coral_listening,__ATOMIC_ACQUIRE)) return;
    lck_mtx_lock(&coral_view_lock);
    __atomic_store_n(&coral_graphics,true,__ATOMIC_RELEASE);
    lck_mtx_unlock(&coral_view_lock);
}

#if defined(CORAL_NATIVE) && !defined(CORAL_BENCH)
#include "coral_migration_watch.h"
#ifdef CORAL_DATA
#include "coral_history.h"
#endif
#endif
bool coral_history_available(void)
{
#ifdef CORAL_DATA
    return coral_bar_log && __atomic_load_n(&coral_page_latest,__ATOMIC_ACQUIRE)!=0 &&
        __atomic_load_n(&coral_panel_users,__ATOMIC_ACQUIRE)==CORAL_PANEL_CLOSED;
#else
    return false;
#endif
}
void coral_history_page(unsigned page)
{
#ifdef CORAL_DATA
    if (!coral_history_available()) return;
    unsigned latest=__atomic_load_n(&coral_page_latest,__ATOMIC_ACQUIRE);
    unsigned first=__atomic_load_n(&coral_page_sb,__ATOMIC_ACQUIRE);
    unsigned plugin=__atomic_load_n(&coral_page_pl,__ATOMIC_ACQUIRE);
    unsigned id=page ? (plugin ? plugin : latest) : (first ? first : latest);
    const char *title=page && plugin ? "PRIOR TO PL FAILURE" : "LAST SAMPLE";
    if (!page && first) {
        unsigned why=__atomic_load_n(&coral_sb_reason,__ATOMIC_ACQUIRE);
        title=(why>>8)!=coral_pages[first].sb ? "PRIOR TO SB EXIT" :
            (why&255)==CORAL_WHY_CHECKIN ? "SB NO CHECKINS" :
            (why&255)==CORAL_WHY_MISSING ? "SB SENSOR REPORT" :
            (why&255)==CORAL_WHY_OTHER ? "SB OTHER WD MESSAGE" : "SB NO WD TEXT";
    }
    coral_history_draw((volatile uint32_t *)vinfo.v_baseaddr,id,title);
#else
    (void)page;
#endif
}
struct coral_tasks {
    unsigned springboard, backboard, total, setup, services, thermal, migrator;
#if CORAL_DSU
    unsigned plugins,helpers;
    struct coral_worker worker;
    unsigned wait_sb,wait_tm,wait_dm,wait_pl;
#endif
};
static int coral_task(proc_t proc, void *arg)
{
    struct coral_tasks *tasks=arg;
    const char *name=proc_best_name(proc);
#ifdef CORAL_WD_TRIAL
    if (!strcmp(name,"watchdogd"))
        __atomic_fetch_or(&coral_seen,CORAL_WD_OBSERVED,__ATOMIC_RELEASE);
#endif
    tasks->total++;
    unsigned setup=coral_setup_task(name),services=coral_service_mask(name);
    tasks->setup|=setup;
    tasks->services|=services;
    if (setup==1) tasks->migrator=(unsigned)proc_pid(proc);
#if CORAL_DSU
    if (coral_bar_log) {
#if defined(CORAL_NATIVE) && !defined(CORAL_BENCH)
        coral_server_observe(proc,name);
#ifdef CORAL_DATA
        if (setup==1) coral_observe_wait(CORAL_MIGRATOR,proc_task(proc));
        if (services==(1u<<5)) coral_observe_wait(CORAL_THERMAL,proc_task(proc));
        if (!strcmp(name,"SpringBoard")) coral_observe_wait(CORAL_SPRING,proc_task(proc));
#endif
        if (setup==1) tasks->wait_dm=coral_wait_hint(proc_task(proc));
        if (services==(1u<<5)) tasks->wait_tm=coral_wait_hint(proc_task(proc));
        if (!strcmp(name,"SpringBoard")) tasks->wait_sb=coral_wait_hint(proc_task(proc));
#endif
        if (coral_plugin_task(name)) {
            ++tasks->plugins;
            uint64_t uid=proc_uniqueid(proc);
            if (uid && (!tasks->worker.uid || uid<tasks->worker.uid)) {
                // This callback holds a proc reference. Only read the
                // CPU ledger here, never while handling an exit or panic.
                task_t task=proc_task(proc);
                if (task) {
#if defined(CORAL_NATIVE) && !defined(CORAL_BENCH)
                    tasks->wait_pl=coral_wait_hint(task);
#ifdef CORAL_DATA
                    coral_observe_wait(CORAL_WRAPPER,task);
#endif
#endif
                    uint64_t ns=0;
                    absolutetime_to_nanoseconds(get_task_cpu_time(task),&ns);
                    tasks->worker=(struct coral_worker){.uid=uid,.pid=(unsigned)proc_pid(proc),
                                                       .cpu_ms=ns/NSEC_PER_MSEC};
                }
            }
        }
        if (!strcmp(name,"datamigratorhelper")) ++tasks->helpers;
    }
#endif
    if (services==(1u<<5)) tasks->thermal=(unsigned)proc_pid(proc);
    if (!strcmp(name,"SpringBoard")) tasks->springboard=(unsigned)proc_pid(proc);
    if (!strcmp(name,"backboardd")) tasks->backboard=(unsigned)proc_pid(proc);
    return PROC_RETURNED;
}

static void coral_row(volatile uint32_t *fb, unsigned y, const char *key,
                      const char *value, uint32_t colour)
{
    label(fb,SIDE,y,10,WHITE,key);
    fill(fb,838,y,580,74,DARK);
    label(fb,840,y,10,colour,value);
}

static void coral_number(volatile uint32_t *fb, unsigned y, const char *key,
                         unsigned value, bool show, uint32_t colour)
{
    char num[16];
    snprintf(num,sizeof(num),"%u",value);
    coral_row(fb,y,key,show ? num : "--",show ? colour : MUTED);
}

#if CORAL_DSU
uint64_t coral_dsu_progress(void);
void coral_dsu_cache(struct coral_cache_sample *sample);
uint64_t coral_dsu_timing(void);
uint64_t coral_dsu_sweep(void);
uint64_t coral_dsu_batches(void);
uint64_t coral_dsu_link(void);
bool coral_dsu_arm_digest(void);
unsigned coral_job_state(void);
#if defined(CORAL_NATIVE) && !defined(CORAL_BENCH)
unsigned coral_mac_state(void);
#endif

// Both displays consume completed observations only. Keep direct hardware
// reads, lookups and storage locks out of this function and its callees.
static struct coral_ufs_view coral_ufs_snapshot(const struct coral_tasks *tasks,unsigned sec,
                                                unsigned seen,unsigned setup,const char *last_exit)
{
    struct coral_ufs_view s={
        .seen=seen,.setup=setup,.jobs=coral_job_state(),.seconds=sec,.beats=coral_watchdog_beats(),
        .touch_hid=coral_touch_activity(),.key_hid=coral_keys_activity(),
#if defined(CORAL_NATIVE) && !defined(CORAL_BENCH)
        .mac=coral_mac_state(),
#endif
        .springboard=tasks->springboard,.backboard=tasks->backboard,.processes=tasks->total,
        .temperature=__atomic_load_n(&coral_temperature,__ATOMIC_ACQUIRE),
        .battery=__atomic_load_n(&coral_battery,__ATOMIC_ACQUIRE),
        .skin=__atomic_load_n(&skin_reading,__ATOMIC_ACQUIRE),
        .fcc=__atomic_load_n(&fcc_status,__ATOMIC_ACQUIRE),
        .lmh=coral_lmh_snapshot(),
        .peak_channel=__atomic_load_n(&coral_peak_channel,__ATOMIC_ACQUIRE),
        .heat=__atomic_load_n(&coral_reductions,__ATOMIC_RELAXED),
        .invalid=__atomic_load_n(&coral_input_drops,__ATOMIC_RELAXED),
        .products=coral_temp_activity(1),.clock_mode=coral_clock_mode,
        .storage=coral_dsu_progress(),.io=coral_dsu_timing(),.sweep=coral_dsu_sweep(),
        .batches=coral_dsu_batches(),.link=coral_dsu_link(),.exit_text=last_exit,
        .arm_digest=coral_dsu_arm_digest(),
        .health={.thermal=tasks->thermal,.migrator=tasks->migrator}
    };
    s.health.tm_exits=__atomic_load_n(&coral_tm_exits,__ATOMIC_ACQUIRE);
    s.health.reason=__atomic_load_n(&coral_tm_reason,__ATOMIC_RELAXED);
    s.health.missing=__atomic_load_n(&coral_tm_missing,__ATOMIC_RELAXED);
    s.health.dm_exits=__atomic_load_n(&coral_dm_exits,__ATOMIC_ACQUIRE);
    s.health.dm_status=__atomic_load_n(&coral_dm_status,__ATOMIC_RELAXED);
    s.health.dm_kill=__atomic_load_n(&coral_migration.first[CORAL_DM],__ATOMIC_ACQUIRE);
    if (coral_bar_log) {
        // Independent samples for display only, including cached vnodes.
        s.vnodes=(unsigned)__atomic_load_n(&numvnodes,__ATOMIC_RELAXED);
        s.vnode_target=(unsigned)__atomic_load_n(&desiredvnodes,__ATOMIC_RELAXED);
    }
    coral_read_transfers(&s.health,&coral_transfers,sec);
    coral_clock_snapshot(s.mhz);
    return s;
}

static void coral_live_ufs(volatile uint32_t *fb,const struct coral_tasks *tasks,unsigned sec,
                           unsigned seen,unsigned setup,const char *last_exit)
{
    struct coral_ufs_view s=coral_ufs_snapshot(tasks,sec,seen,setup,last_exit);
    coral_draw_ufs_view(fb,&s);
}

static void coral_ufs_end(volatile uint32_t *fb,bool timer,const char *reason,
                          const char *log,const struct coral_return_info *info)
{
    uint64_t sample=__atomic_load_n(&coral_sample,__ATOMIC_ACQUIRE);
    uint64_t pids=__atomic_load_n(&coral_service_pids,__ATOMIC_ACQUIRE);
    struct coral_tasks tasks={
        .springboard=(unsigned)sample&0x1ffff,.backboard=(unsigned)(sample>>17)&0x1ffff,
        .thermal=(unsigned)pids&0x1ffff,.migrator=(unsigned)(pids>>17)&0x1ffff,
        .total=(unsigned)(pids>>34)&0x1ffff,.plugins=(unsigned)(pids>>51)
    };
    unsigned seen=__atomic_load_n(&coral_seen,__ATOMIC_ACQUIRE);
    unsigned setup=__atomic_load_n(&coral_setup_sample,__ATOMIC_ACQUIRE);
    struct coral_end_view v={
        .u=coral_ufs_snapshot(&tasks,(unsigned)(sample>>34),seen,setup,NULL),
        .reason=reason,.timer=timer,.trace=coral_bar_log,.plugins=tasks.plugins,
        .swaps=__atomic_load_n(&coral_swaps,__ATOMIC_RELAXED),
        .services=__atomic_load_n(&coral_service_sample,__ATOMIC_ACQUIRE),
        .wrappers=__atomic_load_n(&coral_plugin_exits,__ATOMIC_ACQUIRE),
        .failures=__atomic_load_n(&coral_plugin_failures,__ATOMIC_RELAXED),
        .dm_last=__atomic_load_n(&coral_dm_history.last,__ATOMIC_ACQUIRE),
        .pl_failed=__atomic_load_n(&coral_pl_failures.first,__ATOMIC_ACQUIRE),
        .pl_kill=__atomic_load_n(&coral_migration.first[CORAL_PL],__ATOMIC_ACQUIRE),
        .longest=__atomic_load_n(&coral_worker_longest,__ATOMIC_ACQUIRE),
        .memory=__atomic_load_n(&coral_memory,__ATOMIC_ACQUIRE),
        .range=__atomic_load_n(&coral_memory_range,__ATOMIC_ACQUIRE),
        .sb_first=__atomic_load_n(&coral_sb.first,__ATOMIC_ACQUIRE),
        .sb_last=__atomic_load_n(&coral_sb.last,__ATOMIC_ACQUIRE),
        .tm_first=__atomic_load_n(&coral_heat_exits.first,__ATOMIC_ACQUIRE),
        .tm_last=__atomic_load_n(&coral_heat_exits.last,__ATOMIC_ACQUIRE),
        .tm_delivery=__atomic_load_n(&coral_tm_transport,__ATOMIC_ACQUIRE),
        .missing=coral_watchdog_sensors()|__atomic_load_n(&coral_tm_sensor_history,__ATOMIC_RELAXED),
        .products0=coral_temp_activity(0)
    };
    coral_display_copy(v.display,coral_display_events);
    for (unsigned i=0;i<CORAL_EXIT_SERVICES;i++)
        v.other[i]=__atomic_load_n(&coral_exits[i],__ATOMIC_RELAXED);
    for (unsigned i=0;i<CORAL_OSM_GROUPS;i++)
        v.vote[i]=__atomic_load_n(&coral_clock_votes[i],__ATOMIC_ACQUIRE);
    if (coral_bar_log) coral_dsu_cache(&v.cache);
    coral_end_detail(&v,log,info,vm_kernel_stext,vm_kernel_etext,debugger_panic_caller);
    coral_draw_end_view(fb,&v);
#if CORAL_GPU
    struct coral_gpu_view gpu={0};
    char line[CORAL_GPU_LINE];
    coral_gpu_view_copy(&gpu);
    bool warn=coral_gpu_line(line,&gpu);
    label(fb,SIDE,2994,6,warn ? AMBER : MINT,line);
#endif
}
#endif

static void coral_storage_row(volatile uint32_t *fb,unsigned misses)
{
#if CORAL_DSU
    (void)misses;
    uint64_t progress=coral_dsu_progress();
    unsigned error=(unsigned)(progress>>32);
    coral_number(fb,2020,"UFS CODE",error,progress!=0,error ? AMBER : MINT);
    coral_number(fb,2160,"UFS 64K",(unsigned)progress,progress!=0,WHITE);
    unsigned jobs=coral_job_state();
    if (jobs==8) coral_row(fb,2300,"JOBS CHECK","PASS",MINT);
    else coral_number(fb,2300,"JOBS CHECK",jobs,true,jobs>1 ? AMBER : MUTED);
    if (coral_guarded) {
        char row[18];
        coral_temp_label(row,coral_temp_activity(1));
        row[1]='Y';
        fill(fb,SIDE,2420,WIDTH-2*SIDE,74,DARK);
        label(fb,SIDE,2420,9,MINT,row);
        unsigned seen=__atomic_load_n(&coral_seen,__ATOMIC_ACQUIRE);
        fill(fb,SIDE,2490,WIDTH-2*SIDE,70,DARK);
        if (seen&CORAL_APPS)
            label(fb,SIDE,2490,8,MINT,(seen&CORAL_SETUP_PREFS) ? "APPS 50 PREFS SET" : "APPS 50");
    }
#else
    coral_number(fb,2020,"APFS MISSES",misses,true,misses ? AMBER : MINT);
#endif
}

static void coral_miss_labels(volatile uint32_t *fb)
{
    for (unsigned i=0; i<CORAL_MISS_LABELS; ++i) {
        uint64_t id=__atomic_load_n(&coral_missing[i],__ATOMIC_RELAXED);
        if (!id) continue;
        char number[16];
        snprintf(number,sizeof(number),"%u",(unsigned)(id-1));
        label(fb,SIDE+640*(i%2),2180+135*(i/2),11,AMBER,number);
    }
}

static void coral_log_label(char *line, size_t size, unsigned role)
{
    static const char *const tags[CORAL_LOG_ROLES]={"LB","LS","LD"};
    unsigned times=__atomic_load_n(&coral_log_times[role],__ATOMIC_ACQUIRE);
    unsigned at=role<2 ? __atomic_load_n(&coral_attempt_times[role],__ATOMIC_ACQUIRE) : 0;
    if (at) {
        if (!times) snprintf(line,size,"%s %u/-/-",tags[role],at-1);
        else if (!(times>>16)) snprintf(line,size,"%s %u/%u/-",tags[role],at-1,times-1);
        else snprintf(line,size,"%s %u/%u/%u",tags[role],at-1,(times&65535)-1,(times>>16)-1);
    } else if (!times) snprintf(line,size,"%s -",tags[role]);
    else if (!(times>>16)) snprintf(line,size,"%s %u/-",tags[role],times-1);
    else snprintf(line,size,"%s %u/%u",tags[role],(times&65535)-1,(times>>16)-1);
}

// The camera can see this before an early restart, even if the final
// report has no spare slots. Never draw over an IOSurface.
static void coral_pin_row(volatile uint32_t *fb, bool final)
{
    uint64_t pins;
    uint32_t vote;
    if (!coral_tm[0]) return;
    char line[]="P 00000000 00000000 C0000 L0";
    static const char digits[]="0123456789ABCDEF";
    bool sampled=coral_fts_inherited(&pins,&vote);
    if (sampled) {
        for (unsigned i=0; i<16; ++i) line[2+i+(i>=8)]=digits[(pins>>(60-4*i))&15];
        for (unsigned i=0; i<4; ++i) line[21+i]=digits[(vote>>(12-4*i))&15];
    }
    line[27]=digits[__atomic_load_n(&coral_log_seen,__ATOMIC_RELAXED)&15];
    // The third pair of exit fields occupies rows 295 through 343.
    if (!final) fill(fb,SIDE,300,WIDTH-2*SIDE,62,DARK);
    label(fb,SIDE,final ? 346 : 300,final ? 6 : 7,WHITE,sampled ? line : line+26);
}

static void coral_live_services(volatile uint32_t *fb)
{
    if (!coral_tm[0]) return;
    char line[32];
    fill(fb,SIDE,125,WIDTH-2*SIDE,170,DARK);
    // On UFS the first two service cells show the live thermal and
    // migration PIDs. A thermal exit replaces the pin survey with context.
#if CORAL_DSU
    if (__atomic_load_n(&coral_tm_exits,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&coral_migration.first[CORAL_DM],__ATOMIC_ACQUIRE))
        fill(fb,SIDE,300,WIDTH-2*SIDE,62,DARK);
    else
#endif
        coral_pin_row(fb,false);
    for (unsigned i=0; i<CORAL_LOG_ROLES; i++) {
#if CORAL_DSU
        if (i!=CORAL_LOG_DAEMON || coral_bar_log) continue;
#endif
        coral_log_label(line,sizeof(line),i);
        label(fb,SIDE+640*(i%2),125+85*(i/2),7,WHITE,line);
    }
    unsigned fts=coral_fts_progress();
    if (fts) {
        snprintf(line,sizeof(line),"FT %u/%u H%u",fts>>8,fts&255,coral_touch_activity());
        label(fb,SIDE+640,210,7,(fts&255) ? AMBER : MINT,line);
    }
}

// The final display is a separate report. It uses the last completed
// two-second sample and never walks processes from a panic handler.
static void coral_summary(volatile uint32_t *fb, bool expanded)
{
    uint64_t sample=__atomic_load_n(&coral_sample,__ATOMIC_ACQUIRE);
    unsigned sb=(unsigned)(sample&0x1ffff), bb=(unsigned)((sample>>17)&0x1ffff);
    unsigned sec=(unsigned)(sample>>34);
    unsigned beats=coral_watchdog_beats();
    unsigned misses=__atomic_load_n(&coral_misses,__ATOMIC_ACQUIRE);
    unsigned swaps=__atomic_load_n(&coral_swaps,__ATOMIC_RELAXED);
    fill(fb,0,0,WIDTH,HEIGHT,DARK);
    if (!expanded && coral_tm[0]) {
        char row[24];
        coral_service_label(__atomic_load_n(&coral_service_sample,__ATOMIC_ACQUIRE),row);
        label(fb,SIDE,405,8,MINT,row);
    } else if (!expanded) label(fb,SIDE,395,11,MINT,"XNU END REPORT");
    coral_pin_row(fb,true);
    fill(fb,SIDE,550,WIDTH-2*SIDE,5,MUTED);
    uint64_t activity=coral_temp_activity(0);
    unsigned fts=coral_fts_progress();
    unsigned role=0;
    for (unsigned i=0; i<CORAL_EXIT_SERVICES; i++) {
        unsigned word=__atomic_load_n(&coral_exits[i],__ATOMIC_RELAXED);
        char line[32];
        if (!word) {
            if (activity) {
                coral_temp_label(line,activity);
                label(fb,SIDE+640*(i%2),125+85*(i/2),6,MINT,line);
                activity=0;
            } else if (fts) {
                snprintf(line,sizeof(line),"FT %u/%u H%u",fts>>8,fts&255,coral_touch_activity());
                label(fb,SIDE+640*(i%2),125+85*(i/2),7,(fts&255) ? AMBER : MINT,line);
                fts=0;
            } else if (role<CORAL_LOG_ROLES && coral_tm[0]) {
                coral_log_label(line,sizeof(line),role);
                label(fb,SIDE+640*(i%2),125+85*(i/2),7,WHITE,line);
                ++role;
            }
            continue;
        }
        // Six compact PID/signal/namespace fields above the title. The
        // missed-page grid starts at row 600 and must not erase these.
        snprintf(line,sizeof(line),"%s %u/%u/%u",coral_exit_tags[i],
                 word>>13,(word>>8)&31,word&255);
        label(fb,SIDE+640*(i%2),125+85*(i/2),7,AMBER,line);
    }
    // Preserve the six human-readable numbers at the same positions so
    // the reader can validate either grid against the original sample.
    coral_miss_labels(fb);
    for (unsigned i=0; i<3; ++i) {
        unsigned page=__atomic_load_n(&coral_service_reads[i],__ATOMIC_RELAXED);
        if (page) {
            char row[20];
            static const char *const names[]={"BB","SB","TM"};
            snprintf(row,sizeof(row),"%s %u",names[i],page-1);
            label(fb,SIDE+418*i,490,6,AMBER,row);
        }
    }
    if (expanded) {
        char row[64];
        snprintf(row,sizeof(row),"SB %u BB %u T %u",sb,bb,sec);
        label(fb,SIDE,1860,8,WHITE,row);
        snprintf(row,sizeof(row),"SW %u WD %u M %u",swaps,beats,misses);
        label(fb,SIDE,1960,strlen(row)>25 ? 6 : 8,WHITE,row);
        return;
    }
    coral_number(fb,1380,"SB PID",sb,sb!=0,MINT);
    coral_number(fb,1525,"BB PID",bb,bb!=0,MINT);
    coral_number(fb,1670,"SWAPS",swaps,true,WHITE);
    coral_number(fb,1815,"SAMPLE S",sec,true,WHITE);
    coral_number(fb,1920,"WD BEATS",beats,true,beats ? MINT : MUTED);
    coral_storage_row(fb,misses);
}

static void coral_refresh(struct coral_tasks tasks)
{
    uint64_t elapsed_ns;
    absolutetime_to_nanoseconds(mach_absolute_time()-coral_view_start,&elapsed_ns);
    unsigned sec=(unsigned)(elapsed_ns/NSEC_PER_SEC);
    unsigned prior=__atomic_load_n(&coral_service_sample,__ATOMIC_RELAXED);
    __atomic_store_n(&coral_service_sample,coral_service_update(prior,tasks.services),__ATOMIC_RELEASE);
    unsigned before=__atomic_load_n(&coral_setup_sample,__ATOMIC_RELAXED);
    unsigned setup=coral_setup_update(before,tasks.setup);
    if (setup!=before) {
        __atomic_store_n(&coral_setup_sample,setup,__ATOMIC_RELEASE);
        printf("CORAL SETUP seconds=%u dm=%u setup=%u pre=%u\n",sec,
               coral_setup_state(setup,1),coral_setup_state(setup,2),coral_setup_state(setup,4));
    }
#if CORAL_DSU
    // Publish a second independent word. Never walk the process list or
    // wait for an interrupted writer during the terminal report.
    uint64_t services=(tasks.thermal&0x1ffffu)|((uint64_t)(tasks.migrator&0x1ffffu)<<17)|
        ((uint64_t)(tasks.total&0x1ffffu)<<34)|((uint64_t)(tasks.plugins>8191 ? 8191 : tasks.plugins)<<51);
    __atomic_store_n(&coral_service_pids,services,__ATOMIC_RELEASE);
    uint64_t ram=(os_atomic_load(&ramfs_pages_in_use,relaxed)*PAGE_SIZE)>>20;
    uint64_t available=((uint64_t)os_atomic_load(&memorystatus_available_pages,relaxed)*PAGE_SIZE)>>20;
    static unsigned high,low=UINT32_MAX;
    if (ram>high) high=(unsigned)ram;
    if (available<low) low=(unsigned)available;
    __atomic_store_n(&coral_memory_range,((uint64_t)low<<32)|high,__ATOMIC_RELEASE);
    __atomic_store_n(&coral_memory,(available<<32)|(unsigned)ram,__ATOMIC_RELEASE);
#endif
    __atomic_store_n(&coral_sample,((uint64_t)sec<<34) |
                     ((uint64_t)(tasks.backboard&0x1ffff)<<17) |
                     (tasks.springboard&0x1ffff),__ATOMIC_RELEASE);
    unsigned seen=__atomic_load_n(&coral_seen,__ATOMIC_ACQUIRE);
    unsigned misses=__atomic_load_n(&coral_misses,__ATOMIC_ACQUIRE);
    uint64_t first=__atomic_load_n(&coral_missing[0],__ATOMIC_RELAXED);
    static unsigned prev=~0u, prev_sb, prev_bb, prev_misses;
    if (prev!=seen || tasks.springboard!=prev_sb || tasks.backboard!=prev_bb ||
        misses!=prev_misses) {
        printf("CORAL TRACE seconds=%u events=%u sb=%u bb=%u misses=%u first=%llu\n",
               sec,seen,tasks.springboard,tasks.backboard,misses,first ? first-1 : 0);
        prev=seen; prev_sb=tasks.springboard; prev_bb=tasks.backboard; prev_misses=misses;
    }

    // Defer console I/O until outside the loader's log lock.
    static unsigned announced;
    char last_exit[32]={0};
    for (unsigned i=0; i<CORAL_EXIT_SERVICES; i++) {
        unsigned word=__atomic_load_n(&coral_exits[i],__ATOMIC_RELAXED);
        if (!word) continue;
        unsigned pid=word>>13, sig=(word>>8)&31, ns=word&255;
        if (!(announced&(1u<<i))) {
            printf("CORAL EXIT job=%s pid=%u signal=%u namespace=%u\n",coral_exit_tags[i],pid,sig,ns);
            announced|=1u<<i;
        }
        if (!last_exit[0])
            snprintf(last_exit,sizeof(last_exit),"%s %u SIG %u NS %u",coral_exit_tags[i],pid,sig,ns);
    }

#if CORAL_DSU
    struct coral_bar_text progress={0};
    if (coral_bar_log) {
        static struct coral_worker base;
        tasks.worker.seconds=sec;
        uint64_t span=coral_worker_span(&base,tasks.worker);
        if ((span>>43)>(__atomic_load_n(&coral_worker_longest,__ATOMIC_RELAXED)>>43))
            __atomic_store_n(&coral_worker_longest,span,__ATOMIC_RELEASE);
        struct coral_bar_sample sample={
#if defined(CORAL_NATIVE) && !defined(CORAL_BENCH)
            .bundle=coral_current_plugin(tasks.worker.uid),
            .servers=coral_server_finish(),
            .skin=__atomic_load_n(&skin_reading,__ATOMIC_ACQUIRE),
            .fcc=__atomic_load_n(&fcc_status,__ATOMIC_ACQUIRE),
            .lmh=coral_lmh_snapshot(),
            .die_recovered=__atomic_load_n(&coral_die_recovered,__ATOMIC_RELAXED),
            .die_missing=__atomic_load_n(&coral_die_missing,__ATOMIC_RELAXED),
            .limit_low_mhz={__atomic_load_n(&coral_limit_low_mhz[0],__ATOMIC_RELAXED),
                            __atomic_load_n(&coral_limit_low_mhz[1],__ATOMIC_RELAXED)},
            .die=__atomic_load_n(&coral_temperature,__ATOMIC_ACQUIRE),
            .cell=__atomic_load_n(&coral_battery,__ATOMIC_ACQUIRE),
            .peak_channel=__atomic_load_n(&coral_peak_channel,__ATOMIC_RELAXED),
            .input_cuts=__atomic_load_n(&coral_input_drops,__ATOMIC_RELAXED),
            .wait_sb=tasks.wait_sb,.wait_tm=tasks.wait_tm,.wait_pl=tasks.wait_pl,.wait_dm=tasks.wait_dm,
            .mount_ms=coral_acquisition_ms(&coral_mount_ticks),
            .writer_ms=coral_acquisition_ms(&coral_writer_ticks),
#endif
            .worker=span,
            .seen=seen,
            .memory=(available<<32)|(unsigned)ram,
            .seconds=sec,.beats=coral_watchdog_beats(),.swaps=__atomic_load_n(&coral_swaps,__ATOMIC_RELAXED),
            .sb=tasks.springboard,.bb=tasks.backboard,.tm=tasks.thermal,.dm=tasks.migrator,
            .dm_exits=__atomic_load_n(&coral_dm_exits,__ATOMIC_ACQUIRE),
            .dm_status=__atomic_load_n(&coral_dm_status,__ATOMIC_RELAXED),
            .dm_kill=__atomic_load_n(&coral_migration.first[CORAL_DM],__ATOMIC_ACQUIRE),
            .pl_kill=__atomic_load_n(&coral_migration.first[CORAL_PL],__ATOMIC_ACQUIRE),
            .display_enabled=(seen&CORAL_DISPLAY_CONFIGURED)!=0,
            .plugins=tasks.plugins,.helpers=tasks.helpers,
            .exits=__atomic_load_n(&coral_plugin_exits,__ATOMIC_ACQUIRE),
            .failures=__atomic_load_n(&coral_plugin_failures,__ATOMIC_RELAXED),
            .disk=coral_dsu_progress(),.io=coral_dsu_timing()
        };
        coral_display_copy(sample.display,coral_display_events);
        coral_dsu_cache(&sample.cache);
        coral_bar_format(&progress,&sample);
#ifdef CORAL_DATA
        coral_history_collect(&sample,tasks.worker.pid);
        if (tasks.springboard && sec>=42 && (coral_tick/3)%2) {
            unsigned id=__atomic_load_n(&coral_page_latest,__ATOMIC_ACQUIRE);
            progress=coral_pages[id].text;
        }
#endif
    }
#endif
    lck_mtx_lock(&coral_view_lock);
#if CORAL_DSU
    if (coral_bar_log) coral_bar_latest=progress;
#endif
    if (__atomic_load_n(&coral_listening,__ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&coral_graphics,__ATOMIC_ACQUIRE) &&
        coral_panel_ready() && coral_panel_enter(&coral_panel_users)) {
        volatile uint32_t *fb=(volatile uint32_t *)vinfo.v_baseaddr;
        if (!__atomic_load_n(&coral_cleared,__ATOMIC_ACQUIRE)) {
            PE_initialize_console(NULL,kPEGraphicsMode);
            PE_initialize_console(NULL,kPEReleaseScreen);
            fill(fb,0,0,WIDTH,HEIGHT,DARK);
#if !CORAL_DSU
            label(fb,SIDE,395,12,MINT,"XNU STARTUP LOG");
            fill(fb,SIDE,550,WIDTH-2*SIDE,5,MUTED);
#endif
            __atomic_store_n(&coral_cleared,true,__ATOMIC_RELEASE);
        }
        coral_live_services(fb);
#if CORAL_DSU
#ifdef CORAL_DATA
        static bool was_detail;
        bool detail=coral_bar_log && tasks.springboard && sec>=42 && (coral_tick/3)%2;
        if (detail) {
            unsigned id=__atomic_load_n(&coral_page_latest,__ATOMIC_ACQUIRE);
            coral_history_draw(fb,id,"LAUNCH TRACE");
        } else {
            if (was_detail) fill(fb,0,0,WIDTH,HEIGHT,DARK);
            coral_live_ufs(fb,&tasks,sec,seen,setup,last_exit);
        }
        was_detail=detail;
#else
        coral_live_ufs(fb,&tasks,sec,seen,setup,last_exit);
#endif
#if CORAL_GPU
        coral_gpu_rows(fb,CORAL_GPU_ROW);
#endif
#else
        coral_temperature_row(fb);
        coral_gauge_row(fb,2640);
        if (last_exit[0]) {
            fill(fb,SIDE,395,WIDTH-2*SIDE,90,DARK);
            label(fb,SIDE,395,9,AMBER,last_exit);
        }
        const char *shutdown=coral_shutdown_label(seen);
        if (shutdown) coral_reason(fb,shutdown,AMBER);
        if (!coral_miss_grid(fb,false)) {
            const char *keys[]={"OS FILES","LAUNCHD","CACHE SENT","EARLY BOOT"};
            for (unsigned i=0; i<4; i++) {
                bool found=(seen&(1u<<i))!=0;
                const char *value=i==0 ? "15/15" : "SEEN";
                coral_row(fb,680+i*175,keys[i],found ? value : "--",found ? MINT : MUTED);
            }
        }
        coral_number(fb,1380,"SB PID",tasks.springboard,tasks.springboard!=0,MINT);
        coral_number(fb,1525,"BB PID",tasks.backboard,tasks.backboard!=0,MINT);
        coral_number(fb,1670,"PROCESSES",tasks.total,true,WHITE);
        coral_number(fb,1815,"ELAPSED S",sec,true,WHITE);
        unsigned beats=coral_watchdog_beats();
        coral_number(fb,1920,"WD BEATS",beats,true,beats ? MINT : MUTED);
        coral_storage_row(fb,misses);
        coral_miss_labels(fb);
#endif
        coral_panel_leave(&coral_panel_users);
    }
    lck_mtx_unlock(&coral_view_lock);
}

static void coral_view(void *arg, wait_result_t result)
{
#pragma unused(arg,result)
    while (__atomic_load_n(&coral_listening,__ATOMIC_ACQUIRE)) {
        delay_for_interval(2,NSEC_PER_SEC);
        if (!__atomic_load_n(&coral_listening,__ATOMIC_ACQUIRE)) break;
        struct coral_tasks tasks={0};
#if CORAL_GPU
        // An access that is never answered stops one processor. Nothing is
        // mounted yet, so the others may restart the phone.
        struct coral_gpu_view gpu={0};
        coral_gpu_view_copy(&gpu);
        if (coral_gpu_stuck(&gpu)) {
            char text[24];
            snprintf(text,sizeof(text),"GPU STUCK AT %u",gpu.step);
            coral_guard_reset(text);
        }
#endif
#ifdef CORAL_DATA
        coral_activity_begin();
#endif
        proc_iterate(PROC_ALLPROCLIST,coral_task,&tasks,NULL,NULL);
        coral_refresh(tasks);
    }
    thread_terminate(current_thread());
}

// A read returns the last completed sample and never initiates bus I/O.
static int coral_tsens_status SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp,arg1,arg2)
    uint64_t v=__atomic_load_n(&coral_temperature,__ATOMIC_ACQUIRE);
    return SYSCTL_OUT(req,&v,sizeof(v));
}
SYSCTL_DECL(_kern_hakios);
#ifdef CORAL_DATA
static int coral_launch_write SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp,arg1,arg2)
    if (!__atomic_load_n(&coral_listening,__ATOMIC_ACQUIRE) || !coral_bar_log ||
        !(__atomic_load_n(&coral_seen,__ATOMIC_ACQUIRE)&CORAL_DISPLAY_CONFIGURED) ||
        !req->p || strcmp(proc_best_name(req->p),"SpringBoard")) return EPERM;
    struct coral_launch_sample s;
    if (!req->newptr || req->newlen!=sizeof(s) || req->oldptr) return EINVAL;
    int error=SYSCTL_IN(req,&s,sizeof(s));
    if (error) return error;
    if (s.version!=1 || s.frames>CORAL_LAUNCH_DEPTH || s.flags>31 ||
        ((s.flags&CORAL_LAUNCH_PC) && !s.frames)) return EINVAL;
    if (!s.index && (s.frames || !(s.flags&CORAL_LAUNCH_MAIN) || !s.main_tid ||
        s.main_tid!=thread_tid(current_thread()))) return EINVAL;
    lck_mtx_lock(&coral_view_lock);
    coral_launch_live=s;
    coral_launch_at=mach_absolute_time();
    coral_launch_pid=(unsigned)proc_pid(req->p);
    lck_mtx_unlock(&coral_view_lock);
    return 0;
}
SYSCTL_PROC(_kern_hakios, OID_AUTO, coral_launch,
    CTLTYPE_OPAQUE | CTLFLAG_WR | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    NULL,0,coral_launch_write,"S,coral_launch_sample","Coral SpringBoard launch observation");
#endif
#if CORAL_DSU
// Observation only. The display never depends on delivery of an event.
static int coral_display_event_write SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp,arg1,arg2)
    unsigned event;
    if (!__atomic_load_n(&coral_listening,__ATOMIC_ACQUIRE) || !coral_bar_log ||
        !(__atomic_load_n(&coral_seen,__ATOMIC_ACQUIRE)&CORAL_DISPLAY_CONFIGURED) ||
        !req->p) return EPERM;
    if (!req->newptr || req->newlen!=sizeof(event) || req->oldptr) return EINVAL;
    int error=SYSCTL_IN(req,&event,sizeof(event));
    if (error) return error;
    const char *source=coral_display_source(event);
    if (!source) return EINVAL;
    if (strcmp(proc_best_name(req->p),source)) return EPERM;
    return coral_display_record(coral_display_events,event) ? 0 : EINVAL;
}
SYSCTL_PROC(_kern_hakios, OID_AUTO, coral_display,
    CTLTYPE_INT | CTLFLAG_WR | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    NULL,0,coral_display_event_write,"I","Coral display completion observation");
#endif
SYSCTL_PROC(_kern_hakios, OID_AUTO, coral_tsens, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL,0,coral_tsens_status,"S,uint64_t","Coral TSENS sample, valid count, peak and latest");

static int coral_guard_status SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp,arg1,arg2)
    uint64_t last=__atomic_load_n(&coral_healthy_at,__ATOMIC_ACQUIRE);
    uint32_t ok=coral_guarded && coral_sample_current(last,mach_absolute_time(),coral_sensor_limit);
#if CORAL_DSU
    ok=ok && coral_governor_live();
#endif
    return SYSCTL_OUT(req,&ok,sizeof(ok));
}
SYSCTL_PROC(_kern_hakios, OID_AUTO, coral_guard, CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL,0,coral_guard_status,"I","Live Coral thermal guard");
#if CORAL_DSU
static int coral_lmh_report_read SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp,arg1,arg2)
    struct coral_lmh_report r=coral_lmh_snapshot();
    return SYSCTL_OUT(req,&r,sizeof(r));
}
SYSCTL_PROC(_kern_hakios, OID_AUTO, coral_lmh, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL,0,coral_lmh_report_read,"S,coral_lmh_report","Coral LMH controller state");
#endif
#ifdef CORAL_BENCH
#include "coral_bench.h"
void coral_bench_heat(struct coral_bench_report *r);
void coral_bench_heat(struct coral_bench_report *r)
{
    uint64_t v=__atomic_load_n(&coral_temperature,__ATOMIC_ACQUIRE);
    uint64_t b=__atomic_load_n(&coral_battery,__ATOMIC_ACQUIRE);
    uint64_t last=__atomic_load_n(&coral_healthy_at,__ATOMIC_ACQUIRE);
    r->mode=coral_clock_mode;
    r->die=coral_tsens_now(v);
    r->peak=coral_tsens_peak(v);
    r->cell=b&2047;
    r->cuts=__atomic_load_n(&coral_reductions,__ATOMIC_RELAXED);
    r->faults=__atomic_load_n(&coral_input_drops,__ATOMIC_RELAXED);
    r->skin=__atomic_load_n(&skin_reading,__ATOMIC_ACQUIRE);
    r->fcc=__atomic_load_n(&fcc_status,__ATOMIC_ACQUIRE);
    r->lmh=coral_lmh_snapshot();
    r->guard=coral_guarded && coral_governor_live() &&
        !(b>>56) && r->skin && !(r->skin>>60) &&
        !(r->fcc>>24) && coral_tsens_count(v)==28 &&
        coral_sample_current(last,mach_absolute_time(),coral_sensor_limit/2);
    coral_clock_snapshot(r->mhz);
}
#endif

static void coral_sensors(void *arg, wait_result_t result)
{
#pragma unused(arg,result)
    // One owner for temperature publication. Keep the original two-second
    // battery polling interval even when the display stops refreshing.
    bool battery=false;
    while (!coral_trial_finished()) {
        uint64_t deadline;
        clock_interval_to_deadline(1,NSEC_PER_SEC,&deadline);
        coral_sample_temperature();
#if CORAL_DSU
        coral_sensor_tick(battery);
#if defined(CORAL_NATIVE) && !defined(CORAL_BENCH)
        if (battery) {
            extern void coral_cache_pressure(void);
            coral_cache_pressure();
        }
#endif
        coral_sample_clocks();
#else
        if (battery) coral_sample_gauge();
#endif
        battery=!battery;
        clock_delay_until(deadline);
    }
    thread_terminate(current_thread());
}

static void coral_sensors_init(void)
{
    uint32_t tsens=0, gauge=0;
    if (CONFIG_VIRTIO_BLK || !PE_parse_boot_argn("coral_tsens",&tsens,sizeof(tsens)) ||
        tsens!=1) return;
    // Only the physical loader may supply these flags after inspecting
    // the CPU and live FDT. No dependency on storage, UI or a reset time.
    coral_tm[0]=ml_io_map_with_prot(0x0c263000,0x100,VM_PROT_READ);
    coral_tm[1]=ml_io_map_with_prot(0x0c265000,0x100,VM_PROT_READ);
    if (!coral_tm[0] || !coral_tm[1]) return;
    if (PE_parse_boot_argn("coral_gauge",&gauge,sizeof(gauge)) && gauge==1) {
        coral_gauge.gcc=ml_io_map(0x100000,0x53000);
        coral_gauge.south=ml_io_map(0x03d00000,0x64000);
        coral_gauge.se7=ml_io_map(0x89c000,0x4000);
        coral_gauge_enabled=coral_gauge.gcc && coral_gauge.south && coral_gauge.se7;
    }
#if CORAL_DSU
    uint32_t guard=0;
    if (PE_parse_boot_argn("coral_guard",&guard,sizeof(guard)) && guard==1) {
        if (!coral_gauge_enabled) return;
        coral_monitor=thread_call_allocate(coral_sensor_check,NULL);
        coral_guard_call=thread_call_allocate(coral_guard_fire,NULL);
        if (!coral_monitor || !coral_guard_call) return;
        coral_sensor_start=mach_absolute_time();
        clock_interval_to_absolutetime_interval(6,NSEC_PER_SEC,&coral_sensor_limit);
        coral_guarded=true;
        coral_sensor_check(NULL,NULL);
        uint32_t survey=0;
        if (PE_parse_boot_argn("coral_osm",&survey,sizeof(survey)) && (survey==2 || survey==3)) {
            uint32_t direct=0,seconds=1,enable=0;
            if (!PE_parse_boot_argn("coral_dsu",&direct,sizeof(direct)) || direct!=1 ||
                !PE_parse_boot_argn("coral_reset_after",&seconds,sizeof(seconds))) return;
            if (!PE_parse_boot_argn("coral_lmh",&enable,sizeof(enable)) || enable!=1) {
                __atomic_store_n(&coral_lmh_status,CORAL_LMH_BOARD,__ATOMIC_RELEASE);
                return;
            }
#ifdef CORAL_BENCH
            uint32_t bench=0;
            if (seconds!=180 || survey!=2 ||
                !PE_parse_boot_argn("coral_bench",&bench,sizeof(bench)) || bench!=1) return;
#else
            if (seconds) return;
#endif
            skin_error=skin_route();
            volatile uint32_t *base=(volatile uint32_t *)ml_io_map_with_prot(
                CORAL_OSM_FIRST,CORAL_OSM_SPAN,VM_PROT_READ|VM_PROT_WRITE);
            coral_osm_base=base;
            coral_clock_mode=survey;
            for (unsigned i=0;i<CORAL_OSM_GROUPS;++i) {
                const volatile uint32_t *domain=coral_osm_group(base,i);
                if (!coral_steps_init(&coral_clock_steps[i],domain,i)) {
                    coral_clock_mode=10+i;
                    __atomic_store_n(&coral_lmh_status,CORAL_LMH_TABLE,__ATOMIC_RELEASE);
                    break;
                }
                coral_clock_domains[i]=base+(domain-base);
            }
            if (coral_clock_mode==survey) { coral_l3_begin(); coral_cache_begin(); }
        }
    }
#endif
    thread_t thread;
    if (kernel_thread_start(coral_sensors,NULL,&thread)==KERN_SUCCESS) {
        thread_deallocate(thread);
        coral_sensor_thread=true;
    }
}

static void coral_startup_init(void)
{
    uint32_t seconds=0;
    const struct hakios_board *board=hakios_board();
    if (!board || strcmp(board->name,"coral") || strcmp(board->soc,"sm8150")) return;
    coral_sensors_init();
    if (!PE_parse_boot_argn("coral_reset_after",&seconds,sizeof(seconds))) return;
#if CORAL_DSU
    uint32_t direct=0;
    if (seconds || !PE_parse_boot_argn("coral_dsu",&direct,sizeof(direct)) || direct!=1) return;
    uint32_t trace=0;
    coral_bar_log=coral_guarded && !CONFIG_VIRTIO_BLK && !board->display.scanout_pipe &&
        !board->display.flip_region && PE_parse_boot_argn("coral_bar_log",&trace,sizeof(trace)) && trace==1;
#else
    if (!CONFIG_SPARSE_IMAGE ||
        (CONFIG_VIRTIO_BLK ? seconds!=5400 : (seconds && (seconds<30 || (seconds>240 && seconds!=420))))) return;
#endif
#if CORAL_USB
    coral_link_start();
#endif
    coral_view_start=mach_absolute_time();
    __atomic_store_n(&coral_listening,1,__ATOMIC_RELEASE);
    thread_t thread;
    if (kernel_thread_start(coral_view,NULL,&thread)==KERN_SUCCESS) thread_deallocate(thread);
    else __atomic_store_n(&coral_listening,0,__ATOMIC_RELEASE);
}
