// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../drivers/coral_boot_log.h"
#include "../drivers/coral_return.h"
#include "../drivers/coral_heartbeat.h"
#include "../drivers/coral_hid_temp.h"
#include "../drivers/coral_service_health.h"
#include "../drivers/coral_tsens.h"
#include "../drivers/coral_thermal_guard.h"
#include "../drivers/coral_osm.h"
#include "../drivers/coral_io_stats.h"
#include "../drivers/coral_emulation.h"

static void test_large_report(void)
{
    enum { header=256, capacity=512*1024-header, data=384*1024 };
    static char buf[capacity]="panic(cpu 0): userspace panic: watchdogd reported an expired service SpringBoard";
    uintptr_t base=(uintptr_t)buf;
    size_t n=strlen(buf);
    // The previous 256 KiB all-or-nothing check dropped the whole report.
    // A contradictory marker in the binary part must never win the match.
    const char extra[]="Coral missed a watchdogd heartbeat";
    memcpy(buf+1024,extra,sizeof(extra));
    for (size_t used=256*1024-1;used<=256*1024+1;used++) {
        struct coral_return_info r=coral_return_range(base,base+used,capacity,header,n,header+1024);
        assert(r.used==used && r.text==n);
    }
    assert(coral_return_range(base,base+data,capacity,header,n,header+1024).text==n);
    assert(coral_return_range(base,base+capacity,capacity,header,capacity,0).text==256*1024);
    assert(coral_return_range(base,base+data,capacity,header,0,0).text==4096);
    assert(coral_return_range(base,base+n,capacity,header,0,0).text==n);
    assert(coral_return_range(base,base+data,capacity,header,0,header+512).text==512);
    assert(!coral_return_range(base,base+data,capacity,header,n,header+n-1).text);
    assert(!coral_return_range(base,base+data,capacity,header,n,header-1).text);
    assert(!coral_return_range(base,base+data,capacity,header,n,header+data+1).text);
    assert(!coral_return_range(base,base+n,capacity,header,n+1,0).text);
    assert(!coral_return_range(base,base+capacity+1,capacity,header,n,0).text);
    assert(!coral_return_range(base,base+n,capacity+1,header,n,0).text);
    assert(!coral_return_range(base,base,capacity,header,n,0).text);
    assert(!coral_return_range(0,base+n,capacity,header,n,0).text);
    assert(!coral_return_range(UINTPTR_MAX,1,capacity,header,n,0).text);
}

static void test_iohid_temperature(void)
{
    uint64_t sample=coral_tsens_sample(65535,28,735,-35);
    assert(coral_tsens_count(sample)==28 && coral_tsens_seq(sample)==65535);
    assert(coral_tsens_peak(sample)==735 && coral_tsens_now(sample)==-35);
    sample=coral_tsens_sample(0,0,735,-2730);
    assert(!coral_tsens_count(sample) && !coral_tsens_seq(sample));
    assert(coral_tsens_peak(sample)==735 && coral_tsens_now(sample)==-2730);
    int32_t tm[16];
    for (int i=0; i<16; ++i) tm[i]=100+i*10;
    int value;
    assert(coral_cluster_celsius100(tm,CORAL_PERF_AVG,&value) && value==2000);
    assert(coral_cluster_celsius100(tm,CORAL_PERF_MAX,&value) && value==2300);
    assert(coral_cluster_celsius100(tm,CORAL_PRIME_AVG,&value) && value==2200);
    assert(coral_cluster_celsius100(tm,CORAL_PRIME_MAX,&value) && value==2400);
    assert(coral_cluster_celsius100(tm,CORAL_EFF_AVG,&value) && value==1250);
    assert(coral_cluster_celsius100(tm,CORAL_EFF_MAX,&value) && value==1400);
    tm[10]=-2730;
    assert(!coral_cluster_celsius100(tm,CORAL_PRIME_AVG,&value));
    assert(!coral_cluster_celsius100(tm,CORAL_PRIME_MAX,&value));
    assert(!coral_cluster_celsius100(tm,CORAL_CELL_TEMP,&value));
    assert(coral_cluster_celsius100(tm,CORAL_PERF_MAX,&value) && value==2300);
    int32_t tm1[12]={[8]=372,[11]=410};
    assert(coral_accel_celsius100(tm,tm1,CORAL_GPU0_AVG,&value) && value==2500);
    assert(coral_accel_celsius100(tm,tm1,CORAL_GPU1_AVG,&value) && value==4100);
    assert(coral_accel_celsius100(tm,tm1,CORAL_GPU_MAX,&value) && value==4100);
    tm[15]=453;
    assert(coral_accel_celsius100(tm,tm1,CORAL_GPU_MAX,&value) && value==4530);
    tm1[11]=-2730;
    assert(!coral_accel_celsius100(tm,tm1,CORAL_GPU_MAX,&value));
    assert(!coral_accel_celsius100(tm,tm1,CORAL_GPU1_AVG,&value));
    assert(coral_accel_celsius100(tm,tm1,CORAL_GPU0_AVG,&value) && value==4530);
    tm[15]=1501; tm1[11]=400;
    assert(!coral_accel_celsius100(tm,tm1,CORAL_GPU_MAX,&value));
    assert(!coral_accel_celsius100(tm,tm1,CORAL_GPU0_AVG,&value));
    assert(coral_accel_celsius100(tm,tm1,CORAL_NPU_AVG,&value) && value==3720);
    assert(coral_accel_celsius100(tm,tm1,CORAL_NPU_MAX,&value) && value==3720);
    tm1[8]=-401;
    assert(!coral_accel_celsius100(tm,tm1,CORAL_NPU_MAX,&value));
    assert(!coral_accel_celsius100(tm,tm1,CORAL_CELL_TEMP,&value));
    assert(!coral_accel_celsius100(NULL,tm1,CORAL_NPU_MAX,&value));
    assert(!coral_accel_celsius100(tm,tm1,CORAL_GPU1_AVG,NULL));
    // Reference mapping is independent from the product macros.
    static const uint32_t domains[]={0x10001,0x60,0xfffffff,0xffff,0xfff0000,0x880,0x4400};
    int32_t raw[28];
    for (unsigned i=0;i<28;i++) raw[i]=(int)i*21-155;
    for (unsigned i=0;i<7;++i) {
        int sum=0,n=0,max=-400;
        for (unsigned j=0;j<28;++j) if (domains[i]&(1u<<j)) {
            sum+=raw[j]; n++;
            if (raw[j]>max) max=raw[j];
        }
        unsigned first=CORAL_DOMAIN_FIRST+2*i;
        assert(coral_domain_celsius100(raw,raw+16,first,&value) && value==sum*10/n);
        assert(coral_domain_celsius100(raw,raw+16,first+1,&value) && value==max*10);
        for (unsigned j=0;j<28;j++) {
            int saved=raw[j];
            raw[j]=-2730;
            bool valid=!(domains[i]&(1u<<j));
            assert(coral_domain_celsius100(raw,raw+16,first,&value)==valid);
            assert(coral_domain_celsius100(raw,raw+16,first+1,&value)==valid);
            raw[j]=saved;
        }
    }
    assert(!coral_domain_celsius100(raw,raw+16,CORAL_TEMP_COUNT,&value));
    assert(!coral_domain_celsius100(raw,raw+16,CORAL_DOMAIN_FIRST-1,&value));
    int32_t channel[16]={0};
    channel[9]=800;
    struct coral_die die=coral_die_update(0,channel,0);
    assert(!die.isolated && !die.severe && !die.shutdown && !die.hot_domains);
    channel[9]=1100;
    die=coral_die_update(0,channel,0);
    assert(die.isolated==64 && die.severe==64 && !die.shutdown && die.hot_domains==2);
    channel[9]=1250;
    assert(coral_die_update(0,channel,0).shutdown);
    assert(!coral_cell_trip(4200) && !coral_cell_trip(5999) && coral_cell_trip(6000));
    assert(coral_sample_current(100,105,6) && !coral_sample_current(100,106,6));
    assert(!coral_sample_current(100,99,6) && !coral_sample_current(0,0,6));
    assert(!coral_sample_current(1,1,0));
    assert(coral_boot_event_for("CORAL APP ALIASES 50 PASS")==CORAL_APPS);
    assert(!coral_boot_event_for("CORAL APP ALIASES 49 PASS"));
    assert(coral_boot_event_for("CORAL SETUP PREFERENCES PASS")==CORAL_SETUP_PREFS);
    assert(coral_boot_event_for("CORAL POWERLOG PREFERENCES PASS")==CORAL_POWERLOG_WRITTEN);
    assert(coral_boot_event_for("exec: PerfPowerServices started from /usr/libexec/PerfPowerServices")
           ==CORAL_POWERLOG_ATTEMPT);
    assert(coral_boot_event_for("exec: PerfPowerServices refused (boot-arg exec_deny)")==CORAL_POWERLOG_ATTEMPT);
    assert(!coral_boot_event_for("exec: PerfPowerServicesExtended started from /usr/libexec/PerfPowerServicesExtended"));
    assert(coral_boot_event_for("CORAL HOST UUID PASS")==CORAL_HOST_UUID);
    assert(coral_boot_event_for("CORAL HOST UUID UNAVAILABLE")==CORAL_HOST_MISSING);
    assert(!coral_boot_event_for("CORAL HOST UUID PASS extra"));
    assert(coral_boot_event_for("CORAL STAGE fresh var version ready")==CORAL_CURRENT_DATA);
    assert(coral_boot_event_for("CORAL STAGE migration result seeded")==CORAL_MIGRATION_SEEDED);
    assert(!coral_boot_event_for("CORAL STAGE fresh var version"));
    char setup_label[12];
    coral_setup_label(coral_setup_update(1,6),setup_label);
    assert(!strcmp(setup_label,"DM1 SU2 PB2"));
    uint64_t masks[2]={0};
    for (unsigned i=0; i<CORAL_TEMP_COUNT; ++i) {
        masks[i/16]|=coral_temp_bit(i,CORAL_TEMP_PUBLISHED);
        if (i!=CORAL_GPU1_AVG) masks[i/16]|=coral_temp_bit(i,CORAL_TEMP_OPENED);
    }
    masks[0]|=coral_temp_bit(CORAL_NPU_MAX,CORAL_TEMP_COPIED);
    assert(!coral_temp_bit(CORAL_TEMP_COUNT,0) && !coral_temp_bit(1,64));
    char hx[18];
    coral_temp_label(hx,masks[0]);
    assert(!strcmp(hx,"HX FFFF/FDFF/0800"));
    coral_temp_label(hx,masks[1]);
    assert(!strcmp(hx,"HX 03FF/03FF/0000"));
    struct coral_temp_event e;
    memset(&e,0xff,sizeof(e));
    assert(coral_temp_encode(&e,2325,11,100,104,5));
    assert(sizeof(e)==48 && e.timestamp==100 && e.sender==11 && e.count==1);
    assert(!e.options && !e.attributes && !e.event_options && !e.depth_and_reserved);
    assert(e.type==15 && e.size==20 && e.level==0x174000);
    assert(coral_temp_encode(&e,-125,11,100,100,5) && e.level==-81920);
    assert(!coral_temp_encode(&e,0,11,100,105,5));
    assert(!coral_temp_encode(&e,0,11,100,99,5));
    assert(!coral_temp_encode(&e,0,11,0,0,5));
    assert(!coral_temp_encode(&e,0,0,100,100,5));
    assert(!coral_temp_encode(&e,-4001,11,100,100,5));
    assert(!coral_temp_encode(&e,15001,11,100,100,5));
}

static void test_service_health(void)
{
    struct coral_temp_transfers stats={0};
    struct coral_service_health h={.thermal=61};
    coral_read_transfers(&h,&stats,0);
    assert(!h.recent && !h.direct && h.age==UINT32_MAX && !h.errors);
    for (unsigned ch=0;ch<CORAL_TEMP_COUNT;ch++)
        coral_track_transfer(&stats,ch,ch ? 61 : 24,100,true);
    // Neither a failure nor a late completion replaces a newer sample.
    coral_track_transfer(&stats,2,81,99,true);
    coral_track_transfer(&stats,3,61,126,false);
    coral_track_transfer(&stats,CORAL_TEMP_COUNT,61,126,false);
    coral_read_transfers(&h,&stats,129);
    assert(h.recent==26 && h.direct==25 && h.age==29 && h.errors==1);
    uint64_t delivery=coral_tm_delivery(&stats,61,129);
    assert(delivery==((61ULL<<32)|(26<<8)|25));
    assert(coral_tm_delivery(&stats,211,129)==((211ULL<<32)|(26<<8)));
    assert(coral_tm_delivery(&stats,61,130)==(61ULL<<32));
    h.thermal=211;
    coral_read_transfers(&h,&stats,129);
    assert(h.recent==26 && !h.direct);
    coral_track_transfer(&stats,6,211,131,true);
    coral_read_transfers(&h,&stats,130);
    assert(!h.recent && !h.direct && h.age==30);
    coral_read_transfers(&h,&stats,131);
    assert(h.recent==1 && h.direct==1 && !h.age);
}

static void test_watchdog(void)
{
    struct coral_heartbeat clock={180,0,false};
    assert(coral_watch_beat(&clock,65,110) && clock.count==1);
    assert(!coral_watch_beat(&clock,80,80) && clock.deadline==110);
    assert(coral_watch_beat(&clock,105,150) && clock.count==2);
    assert(!coral_watch_due(&clock,110)); // a stale timer event
    assert(!coral_watch_due(&clock,149));
    assert(coral_watch_due(&clock,150));
    assert(!coral_watch_beat(&clock,151,196) && clock.count==2);
    assert(!coral_watch_beat(&clock,148,193)); // an expired timer stays expired
    struct coral_heartbeat initial={180,0,false};
    assert(!coral_watch_beat(&initial,180,225));
    assert(initial.expired && initial.count==0);
    assert(coral_watch_method(0,0,1,0,0)==CORAL_WD_ENABLED);
    assert(coral_watch_method(5,0,1,0,0)==CORAL_WD_DEFANGED);
    assert(coral_watch_method(1,0,0,0,0)==CORAL_WD_BEAT);
    assert(coral_watch_method(2,0,0,2048,0)==CORAL_WD_REPORT);
    assert(coral_watch_method(9,0,0,0,2)==CORAL_WD_IOKIT);
    assert(coral_watch_method(2,0,0,2047,0)==CORAL_WD_INVALID);
    assert(coral_watch_method(2,0,0,2049,0)==CORAL_WD_INVALID);
    assert(coral_watch_method(0,0,0,0,0)==CORAL_WD_INVALID);
    assert(coral_watch_method(1,1,0,0,0)==CORAL_WD_INVALID);
    assert(coral_watch_method(1,0,0,1,0)==CORAL_WD_INVALID);
    assert(coral_watch_method(1,0,0,0,1)==CORAL_WD_INVALID);
    assert(coral_watch_method(5,0,2,0,0)==CORAL_WD_INVALID);
    assert(coral_watch_method(9,0,0,0,1)==CORAL_WD_INVALID);
    assert(coral_watch_method(3,0,0,0,0)==CORAL_WD_UNSUPPORTED);
}

// A report can end anywhere. Copy every length so ASan sees its true extent.
static void test_cut_reports(void)
{
    static const char *const reports[]={
        "debug\npanic(cpu 3 caller 0x1234): test @example_file.cpp:8765\n"
        "Panicked task 0x5678: 512 pages, 14 threads: pid 65: backboardd\n",
        "panic(cpu 0 caller 0x1):  launchd_cache_loader[24] exited -- "
        "exit reason namespace 7 subcode 0x1 description: Unable to find AMFI\n",
        "no successful checkins from thermalmonitord (2 induced crashes)\n"
        "context: Missing sensor(s): TG0B TG0V mic2 Prs0 TP1A TP2C TP3R TP4H",
    };
    char site[CORAL_SITE_LENGTH],task[16],name[17],label[32];
    uint64_t missing;
    for (unsigned k=0;k<sizeof(reports)/sizeof(*reports);k++) {
        for (size_t len=1;len<=strlen(reports[k]);len++) {
            char *cut=malloc(len);
            assert(cut);
            memcpy(cut,reports[k],len);
            (void)coral_exit_label(false,cut,len);
            (void)coral_critical_detail(cut,len);
            (void)coral_panic_site(cut,len,site);
            (void)coral_panic_task(cut,len,task,name);
            (void)coral_watch_context(cut,(unsigned)len,&missing);
            coral_sensor_label(coral_watch_sensors(cut,len),label);
            assert(strlen(label)<=30);
            free(cut);
        }
    }
    const char *first=reports[0];
    assert(coral_panic_site(first,strlen(first),site) && !strcmp(site,"EXAMPLE_FILE.CPP 8765"));
    assert(coral_panic_task(first,strlen(first),task,name) && !strcmp(name,"BACKBOARDD"));
}

int main(void)
{
    test_large_report();
    test_iohid_temperature();
    test_service_health();
    test_watchdog();
    test_cut_reports();
    // A final report is permitted only when no writer owns the panel.
    unsigned users=0,idle=0;
    assert(coral_panel_enter(&users));
    assert(coral_panel_enter(&users));
    coral_panel_leave(&users);
    assert(!coral_panel_finish(&users));
    assert(!coral_panel_enter(&users));
    coral_panel_leave(&users);
    assert(users==CORAL_PANEL_CLOSED && !coral_panel_enter(&users));
    assert(coral_panel_finish(&idle));
    assert(!coral_panel_finish(&idle) && !coral_panel_enter(&idle));
    return 0;
}
