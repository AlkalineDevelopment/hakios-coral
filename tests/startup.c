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
        assert(!strcmp(coral_exit_label(false,buf,r.text),"PANIC WD SPRINGBOARD"));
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
    const char *failure=coral_watch_failure("thermalmonitord");
    assert(!strcmp(coral_final_label(false,NULL,0,false,NULL),"XNU RETURN"));
    assert(!strcmp(coral_final_label(false,NULL,0,true,NULL),"PANIC NO HEADER"));
    assert(!strcmp(coral_final_label(false,buf,7,true,failure),"PANIC WD THERMAL"));
    assert(!strcmp(coral_final_label(false,buf,n,true,failure),"PANIC WD SPRINGBOARD"));
    assert(!strcmp(coral_final_label(false,NULL,0,false,"PANIC WD TIMEOUT"),"PANIC WD TIMEOUT"));
    assert(!strcmp(coral_final_label(true,NULL,0,true,failure),"TIMED RESET"));
    assert(!strcmp(coral_watch_failure("SpringBoard"),"PANIC WD SPRINGBOARD"));
    assert(!strcmp(coral_watch_failure("SpringBoardHelper"),"PANIC WD SERVICE"));
    assert(!strcmp(coral_watch_failure("backboardd"),"PANIC WD BACKBOARD"));
    assert(!strcmp(coral_watch_failure("runningboardd"),"PANIC WD RUNNINGBD"));
}

static void test_boot_measurements(void)
{
    static uint32_t regs[CORAL_OSM_SPAN/4];
    assert(!coral_osm_group(NULL,0) && !coral_osm_group(regs,3));
    assert(CORAL_OSM_FIRST==0x18323000u);
    assert(coral_osm_group(regs,1)==regs+0x2800/4);
    assert(coral_osm_group(regs,2)==regs+0x4800/4);
    uint32_t *base=regs+0x4800/4;
    assert(!coral_osm_requested(base));
    base[0]=UINT32_MAX;
    assert(!coral_osm_requested(base));
    base[0]=1;
    assert(coral_osm_requested(base)==300);
    base[0x920/4]=39;
    base[(0x110+39*32)/4]=0x40000000u|148;
    assert(coral_osm_requested(base)==2842);
    base[(0x110+39*32)/4]=0x40000000u|37;
    assert(coral_osm_requested(base)==710);
    base[0x920/4]=40;
    assert(!coral_osm_requested(base));
    struct coral_osm_sample s={0};
    unsigned c=UINT32_MAX-4000;
    assert(!coral_osm_rate(&s,c,1));
    c+=2841600000u;
    assert(coral_osm_rate(&s,c,1000000001)==2842 && s.peak==2842);
    c+=300000000u;
    assert(coral_osm_rate(&s,c,2000000001)==300 && s.peak==2842);
    assert(!coral_osm_rate(&s,c+4,4000000001ULL));
    assert(!coral_osm_rate(&s,c+6,4000000000ULL));
    assert(!coral_osm_rate(&s,c+7,4000000002ULL));
    struct coral_io_stats io={.busy=19200000,.wait=9600000,.verify=1920000,
                              .requests=10,.overlapped=7,.peak=4};
    uint64_t n=coral_io_encode(&io);
    assert((n&0xfffff)==10 && ((n>>20)&255)==50 && ((n>>28)&255)==10 &&
           ((n>>36)&255)==70 && n>>44==4);
    assert(!coral_io_pct(1,0) && !coral_io_pct(2,1));
}

static void test_emulation(void)
{
    static struct coral_emu_bank bank[CORAL_EMU_CPUS];
    assert(sizeof(bank)==8*128 && !((uintptr_t)bank%128));
    for (unsigned i=0;i<16;i++) for (unsigned k=0;k<=CORAL_EMU_KINDS;k++)
        for (unsigned n=0;n<=k;n++) coral_emu_count(bank,i,k);
    struct coral_emu_sample last={0},now={.ns=5000000000};
    coral_emu_sum(bank,now.total);
    for (unsigned k=0;k<CORAL_EMU_KINDS;k++) assert(now.total[k]==16*(k+1));
    char rows[4][32];
    // The first sample has no interval, so it must not show boot totals.
    coral_emu_rows(rows,&last,&now);
    assert(!strcmp(rows[0],"RET0 BR0 BL0") && !strcmp(rows[2],"RC0 JS0 SB0"));
    now.ns+=2000000000;
    now.total[CORAL_EMU_RET]+=2400000;
    now.total[CORAL_EMU_BR]+=19998;
    now.total[CORAL_EMU_BLR]+=20000;
    now.total[CORAL_EMU_LDRA]+=1;
    now.total[CORAL_EMU_JS]+=14;
    coral_emu_rows(rows,&last,&now);
    assert(!strcmp(rows[0],"RET1200K BR9999 BL10K") && !strcmp(rows[1],"PAC0 GA0 LD0") &&
           !strcmp(rows[2],"RC0 JS7 SB0"));
    now.ns+=1000000;
    for (unsigned k=0;k<CORAL_EMU_KINDS;k++) now.total[k]+=UINT64_MAX/2000000;
    coral_emu_rows(rows,&last,&now);
    assert(!strcmp(rows[0],"RET9999K BR9999K BL9999K"));
    coral_rewrite_row(rows[3],true,UINT32_MAX,UINT64_MAX,UINT64_MAX);
    assert(!strcmp(rows[3],"RW G999999 W9999M 99999MS"));
    for (unsigned i=0;i<4;i++) assert(strlen(rows[i])<=25);
    coral_rewrite_row(rows[3],true,12,2999999,19200*31);
    assert(!strcmp(rows[3],"RW G12 W2M 31MS"));
    coral_rewrite_row(rows[3],false,0,0,0);
    assert(!strcmp(rows[3],"REWRITE OFF"));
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
    uint64_t missing=~0ULL;
    const char why[]="no successful checkins in 92 seconds. Missing sensor(s): TG0B Tp4x";
    assert(coral_watch_context(NULL,0,&missing)==CORAL_WHY_NONE && !missing);
    assert(coral_watch_context(why,1025,&missing)==CORAL_WHY_NONE);
    assert(coral_watch_context(why,10,&missing)==CORAL_WHY_OTHER && !missing);
    assert(coral_watch_context(why,36,&missing)==CORAL_WHY_CHECKIN && !missing);
    assert(coral_watch_context(why,sizeof(why),&missing)==CORAL_WHY_MISSING);
    assert(missing==(CORAL_SENSOR_FIELD|1ULL|(1ULL<<44)));
    const char blank[]="Missing sensor(s): ";
    assert(coral_watch_context(blank,sizeof(blank),&missing)==CORAL_WHY_OTHER);
    assert(missing==CORAL_SENSOR_FIELD);
    for (size_t i=1;i<sizeof(why);i++) {
        char *shorter=malloc(i);
        assert(shorter);
        memcpy(shorter,why,i);
        (void)coral_watch_context(shorter,(unsigned)i,&missing);
        free(shorter);
    }
}

static void test_watchdog(void)
{
    _Static_assert(CORAL_SENSOR_COUNT<=62,"two flags must fit");
    const char report[]="no successful checkins from thermalmonitord (2 induced crashes)\n"
        "context: Missing sensor(s): mic2, TG0B Prs0 TG0B\r\nservice: TG0V";
    char label[32];
    uint64_t sensors=coral_watch_sensors(report,sizeof(report));
    assert(sensors==(CORAL_SENSOR_FIELD|13));
    coral_sensor_label(sensors,label);
    assert(!strcmp(label,"MISS TG0B MIC2 PRS0"));
    assert(!strcmp(coral_watch_target(report,sizeof(report)),"thermalmonitord"));
    assert(!coral_watch_sensors(NULL,1) && !coral_watch_sensors(report,2049));
    const char after[]="other\0Missing sensor(s): TG0B";
    assert(!coral_watch_sensors(after,sizeof(after)));
    const char other[]="Missing sensor(s): TG0BX TG0V private";
    coral_sensor_label(coral_watch_sensors(other,sizeof(other)),label);
    assert(!strcmp(label,"MISS TG0V+"));
    const char many[]="Missing sensor(s): TG0B TG0V mic2 Prs0 TP1A TP2C TP3R TP4H";
    coral_sensor_label(coral_watch_sensors(many,sizeof(many)),label);
    assert(!strcmp(label,"MISS TG0B TG0V MIC2 PRS0 TP1A+"));
    for (unsigned i=0; i<sizeof(many); i++) {
        char *small=malloc(i ? i : 1);
        memcpy(small,many,i);
        coral_sensor_label(coral_watch_sensors(small,i),label);
        assert(strlen(label)<=30);
        free(small);
    }
    coral_sensor_label(0,label);
    assert(!label[0]);
    const char none[]="Missing sensor(s): \n";
    coral_sensor_label(coral_watch_sensors(none,sizeof(none)),label);
    assert(!strcmp(label,"MISS-"));
    const char primary[]="userspace watchdog timeout: no successful checkins from backboardd (1 induced crash)\n"
                         "status: no successful checkins from SpringBoard ";
    const char secondary[]="no successful checkins from powerdHelper \nno successful checkins from powerd ";
    const char extra[]="unrelated\0no successful checkins from logd ";
    assert(!strcmp(coral_watch_target(primary,sizeof(primary)),"backboardd"));
    assert(!strcmp(coral_watch_target(primary,12),"unknown"));
    assert(!strcmp(coral_watch_target(secondary,sizeof(secondary)),"unknown"));
    assert(!strcmp(coral_watch_target(extra,sizeof(extra)),"unknown"));
    assert(!strcmp(coral_watch_target(NULL,2048),"unknown"));
    assert(!strcmp(coral_watch_target(primary,2049),"unknown"));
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

static void test_exit_lines(void)
{
    unsigned slots[CORAL_EXIT_SERVICES]={0};
    const char *valid="exec: backboardd[65] ends by signal 9, reason namespace 20 code 0x7, from 0x1234";
    const char *invalid[]={
        "prefix exec: backboardd[65] ends by signal 9, reason namespace 20 code 0",
        "exec: backboarddHelper[65] ends by signal 9, reason namespace 20 code 0",
        "exec: backboardd[999999999] ends by signal 9, reason namespace 20 code 0",
        "exec: backboardd[65] ends by signal 32, reason namespace 20 code 0",
        "exec: backboardd[65] ends by signal 9, reason namespace 256 code 0",
        "exec: backboardd[65] ends by signal 9, reason namespace 0 code 0",
        "exec: backboardd[65] ends by signal 9, reason namespace 2"
    };
    for (unsigned i=0; i<sizeof(invalid)/sizeof(*invalid); i++)
        coral_note_exit(slots,invalid[i]);
    for (unsigned i=0; i<CORAL_EXIT_SERVICES; i++) assert(!slots[i]);
    coral_note_exit(slots,valid);
    coral_note_exit(slots,"exec: backboardd[99] ends by signal 6, reason namespace 2 code 0");
    coral_note_exit(slots,"exec: SpringBoard[31] ends by signal 6, reason namespace 15 code 0");
    coral_note_exit(slots,"exec: runningboardd[29] ends by signal 9, reason namespace 1 code 0");
    coral_note_exit(slots,"exec: watchdogd[56] ends by signal 9, reason namespace 20 code 0");
    coral_note_exit(slots,"exec: logd[4] ends by signal 6, reason namespace 15 code 2");
    coral_note_exit(slots,"exec: thermalmonitord[61] ends by signal 9, reason namespace 20 code 1");
    assert(slots[0]==((65u<<13)|(9u<<8)|20u) && !strcmp(coral_exit_tags[0],"BB"));
    assert(slots[1]==((31u<<13)|(6u<<8)|15u) && !strcmp(coral_exit_tags[1],"SB"));
    assert(slots[2]==((29u<<13)|(9u<<8)|1u) && !strcmp(coral_exit_tags[2],"RB"));
    assert(slots[3]==((56u<<13)|(9u<<8)|20u) && !strcmp(coral_exit_tags[3],"WD"));
    assert(slots[4]==((4u<<13)|(6u<<8)|15u) && !strcmp(coral_exit_tags[4],"LG"));
    assert(slots[5]==((61u<<13)|(9u<<8)|20u) && !strcmp(coral_exit_tags[5],"TM"));
}

int main(void)
{
    test_large_report();
    test_boot_measurements();
    unsigned logs[CORAL_LOG_ROLES]={0};
    for (unsigned i=0;i<4;i++) assert(coral_log_pending(logs,(i&2)!=0,(i&1)!=0));
    coral_log_sample(logs,"backboardd",true,false,2);
    coral_log_sample(logs,"logd",false,true,3);
    coral_log_sample(logs,"notlogd",false,false,3);
    assert(!logs[0] && !logs[1] && !logs[2]);
    coral_log_sample(logs,"backboardd",false,true,5);
    coral_log_sample(logs,"backboardd",false,true,7);
    coral_log_sample(logs,"logd",false,false,8);
    assert(!coral_log_pending(logs,false,false) && coral_log_pending(logs,true,true));
    assert(coral_log_pending(logs,false,true));
    coral_log_sample(logs,"logd",true,true,9);
    coral_log_sample(logs,"backboardd",true,false,10);
    coral_log_sample(logs,"backboardd",true,false,12);
    coral_log_sample(logs,"SpringBoard",false,true,0);
    assert(logs[CORAL_LOG_BB]==(6u|(11u<<16)));
    assert(logs[CORAL_LOG_DAEMON]==(9u|(10u<<16)));
    assert(logs[CORAL_LOG_SB]==1);
    assert(!coral_log_pending(logs,false,true) && coral_log_pending(logs,true,false));
    coral_log_sample(logs,"SpringBoard",true,false,65535);
    assert(coral_log_pending(logs,true,false));
    coral_log_sample(logs,"SpringBoard",true,false,65534);
    for (unsigned i=0;i<4;i++) assert(!coral_log_pending(logs,(i&2)!=0,(i&1)!=0));
    test_iohid_temperature();
    test_emulation();
    assert(coral_setup_task("com.apple.datamigrator")==1);
    assert(coral_setup_task("Setup")==2 && coral_setup_task("PreBoard")==4);
    assert(!coral_setup_task("SetupHelper") && !coral_setup_task("SpringBoard"));
    unsigned sample=coral_setup_update(0,1);
    assert(coral_setup_state(sample,1)==2 && !coral_setup_state(sample,2));
    sample=coral_setup_update(sample,6);
    assert(coral_setup_state(sample,1)==1 && coral_setup_state(sample,2)==2);
    assert(coral_setup_state(sample,4)==2 && coral_setup_update(sample,0)==7);
    char service_row[24];
    unsigned active=coral_service_mask("runningboardd")|coral_service_mask("accessoryd");
    assert(active==3 && coral_service_mask("accessoryd.other")==0 && !coral_service_mask(NULL));
    active=coral_service_update(coral_service_update(0,active),0xfe);
    coral_service_label(active,service_row);
    assert(!strcmp(service_row,"R1 A2 L2 H2 W2 T2 X2 D2"));
    coral_service_label(coral_service_update(active,0),service_row);
    assert(!strcmp(service_row,"R1 A1 L1 H1 W1 T1 X1 D1"));
    const char hint[]="userspace panic: critical process crash logd\nwatchdogd";
    assert(coral_launchd_hint(hint,sizeof(hint))==((27u<<16)|0x103));
    assert(!coral_launchd_hint(hint,17));
    assert(!coral_launchd_hint(NULL,0));
    // A final report is permitted only when no writer owns the panel.
    unsigned users=0, idle=0;
    assert(coral_panel_enter(&users));
    assert(coral_panel_enter(&users));
    coral_panel_leave(&users);
    assert(!coral_panel_finish(&users));
    assert(!coral_panel_enter(&users));
    coral_panel_leave(&users);
    assert(users==CORAL_PANEL_CLOSED && !coral_panel_enter(&users));
    assert(coral_panel_finish(&idle));
    assert(!coral_panel_finish(&idle) && !coral_panel_enter(&idle));
    test_exit_lines();
    test_service_health();
    test_watchdog();
    static const char *lines[]={
        "CORAL VOLUMES stage=7 error=0 readonly=3 matched=15 total=15 bytes=9160110",
        "com.apple.xpc.launchd|date <Notice>: Darwin Bootstrapper Version 7.0",
        "Cache sent to launchd successfully",
        "com.apple.xpc.launchd|date (boot) <Notice>: Early boot complete. Continuing system boot."
    };
    for (unsigned i=0; i<4; ++i) {
        assert(coral_boot_event_for(lines[i])==(1u<<i));
        assert(!coral_boot_event_for(lines[i]+1));
    }
    assert(!coral_boot_event_for("CORAL CHECK /sbin/launchd"));
    assert(!coral_boot_event_for("CORAL STAGE exec /sbin/launchd"));
    assert(!coral_boot_event_for("CORAL VOLUMES stage=7 error=1 readonly=3 matched=15 total=15 bytes=9160110"));
    assert(!coral_boot_event_for("Cache sent to launchd successfully?"));
    assert(!coral_boot_event_for("Sending validated cache to launchd"));
    assert(!coral_boot_event_for("com.apple.xpc.launchd|date (boot) <Notice>: Early boot complete"));
    assert(!coral_boot_event_for(""));
    uint64_t misses[CORAL_MISS_SLOTS]={0};
    for (unsigned n=0; n<CORAL_MISS_SLOTS+10; ++n) {
        coral_note_miss(misses,n);
        coral_note_miss(misses,n);
    }
    for (unsigned i=0; i<CORAL_MISS_SLOTS; ++i) {
        assert(misses[i]==i+1);
        uint32_t word=coral_miss_word(misses[i],i);
        assert(word>>8==i+1 && (word&255)==(i+1+17*i)%251);
    }
    assert(!coral_miss_word(0,0) && !coral_miss_word(1u<<22,0));
    assert(!coral_miss_word(1,CORAL_MISS_SLOTS));
    assert(coral_miss_word(3776000,59)>>8==3776000);
    assert(coral_miss_word(3776000,119)>>8==3776000);
    unsigned first[3]={0};
    coral_note_service_read(first,NULL,101);
    coral_note_service_read(first,"kernel_task",12);
    coral_note_service_read(first,"SpringBoardHelper",13);
    coral_note_service_read(first,"backboardd",3776000);
    coral_note_service_read(first,"thermalmonitordHelper",9);
    assert(!first[0] && !first[1] && !first[2]);
    coral_note_service_read(first,"backboardd",0);
    coral_note_service_read(first,"backboardd",9);
    coral_note_service_read(first,"SpringBoard",3775999);
    coral_note_service_read(first,"thermalmonitord",44);
    coral_note_service_read(first,"thermalmonitord",88);
    assert(first[0]==1 && first[1]==3776000 && first[2]==45);
    const char missed[]="panic(cpu 1 caller example): watchdog timeout: Coral missed a watchdogd heartbeat";
    const char expired[]="panic(cpu 1 caller example): userspace panic: watchdogd reported an expired service";
    assert(!strcmp(coral_exit_label(false,missed,sizeof(missed)),"PANIC WD TIMEOUT"));
    assert(!strcmp(coral_exit_label(false,expired,sizeof(expired)),"PANIC WD SERVICE"));
    static const struct { const char *text, *result; } user_panics[]={
        {"critical process crashes: watchdogd", "CRASH WATCHDOGD"},
        {"critical process crashes: com.apple.logd[4]", "CRASH LOGD"},
        {"critical process crashes: logdHelper", "CRITICAL JOB EXIT"},
        {"critical process crashes: unknown, backboardd", "CRITICAL JOB EXIT"},
        {"other\ncritical process crashes: SpringBoard", "USERSPACE PANIC"},
    };
    for (unsigned i=0; i<sizeof(user_panics)/sizeof(*user_panics); i++) {
        char text[200];
        int n=snprintf(text,sizeof(text),"panic(cpu 1): userspace panic: %s",user_panics[i].text);
        assert(n>0 && (size_t)n<sizeof(text));
        assert(!strcmp(coral_exit_label(false,text,(size_t)n),user_panics[i].result));
    }
    const char panic[]="panic(cpu 1 caller example)\0recount.c:585 Assertion failed";
    assert(!strcmp(coral_exit_label(false,panic,sizeof(panic)),"PANIC RECOUNT"));
    assert(!strcmp(coral_exit_label(false,panic,10),"XNU PANIC"));
    assert(!strcmp(coral_exit_label(false,panic,8),"XNU RETURN"));
    assert(!strcmp(coral_exit_label(false,NULL,0),"XNU RETURN"));
    assert(!strcmp(coral_exit_label(true,panic,sizeof(panic)),"TIMED RESET"));
    assert(!strcmp(coral_exit_label(false,"watchdog timeout",16),"XNU RETURN"));
    static const struct { const char *text, *label; } panics[]={
        {"panic(cpu 5) initproc exited","PANIC INIT EXIT"},
        {"panic(cpu 1) watchdog timeout","PANIC WATCHDOG"},
        {"panic(cpu 3) Kernel data abort","PANIC DATA ABORT"},
        {"panic(cpu 4) Assertion failed","PANIC ASSERT"},
    };
    for (unsigned i=0; i<sizeof(panics)/sizeof(*panics); i++) {
        const char *text=panics[i].text;
        assert(!strcmp(coral_exit_label(false,text,strlen(text)),panics[i].label));
        assert(!strcmp(coral_exit_label(false,text,strlen(text)-1),"XNU PANIC"));
    }
    unsigned reported=coral_boot_event_for("com.apple.xpc.launchd|date <Critical>: "
                                            "rebooting due to critical process crashes: runningboardd");
    assert(!strcmp(coral_shutdown_label(reported),"CRASH RUNNINGBOARDD"));
    assert(!coral_shutdown_label(CORAL_BANNER|CORAL_EARLY));
    assert(!coral_boot_event_for("Process[123] crashed: runningboardd."));
    assert(coral_boot_event_for("com.apple.xpc.launchd|date (shutdown) <Notice>: shutdown "
                                "UNINITIALIZED -> COMMITTED")==CORAL_SHUTDOWN);
    assert(!strcmp(coral_shutdown_label(CORAL_SHUTDOWN),"LAUNCHD SHUTDOWN"));
    assert(!strcmp(coral_shutdown_label(coral_boot_event_for("com.apple.xpc.launchd|date "
        "<Critical>: rebooting due to critical process crashes: backboardd")),"CRASH BACKBOARDD"));
    assert(!strcmp(coral_shutdown_label(coral_boot_event_for("com.apple.xpc.launchd|date "
        "<Critical>: rebooting due to critical process crashes: SpringBoard")),"CRASH SPRINGBOARD"));
    assert(!strcmp(coral_shutdown_label(coral_boot_event_for("com.apple.xpc.launchd|date "
        "<Critical>: rebooting due to critical process crashes: anotherd")),"CRITICAL JOB EXIT"));
    const char report[]="debug\0panic(cpu 3 caller 0x1234): test @example_file.cpp:8765\n"
        "Panicked task 0x5678: 512 pages, 14 threads: pid 65: backboardd\n";
    char site[CORAL_SITE_LENGTH], task[16], name[17];
    assert(coral_panic_site(report,sizeof(report),site));
    assert(!strcmp(site,"EXAMPLE_FILE.CPP 8765"));
    assert(coral_panic_task(report,sizeof(report),task,name));
    assert(!strcmp(task,"TASK PID 65") && !strcmp(name,"BACKBOARDD"));
    const char bad_name[]="panic(cpu 3 caller 0x0): test\nPanicked task 0: 3 threads: pid 2: /foo/bar\n";
    assert(coral_panic_task(bad_name,sizeof(bad_name),task,name) && !name[0]);
    assert(coral_panic_index(100,120,104,site) && !strcmp(site,"SITE 0"));
    assert(coral_panic_index(100,120,120,site) && !strcmp(site,"SITE 4"));
    assert(!coral_panic_index(100,120,100,site) && !site[0]);
    assert(!coral_panic_index(100,120,119,site));
    assert(!coral_panic_index(100,120,124,site));
    assert(!coral_panic_index(0,120,100,site));
    assert(!coral_panic_index(100,UINTPTR_MAX,UINTPTR_MAX-3,site));
    assert(coral_panic_index(100,UINTPTR_MAX,100+64*1024*1024,site));
    assert(!strcmp(site,"SITE 16777215"));
    const char assertion[]="panic(cpu 3 caller 0x0): recount.c:585 Assertion failed";
    const char cache_exit[]="prefix\0panic(cpu 0 caller 0x1):  launchd_cache_loader[24] exited -- "
        "exit reason namespace 7 subcode 0x1 description: Unable to find AMFI\n";
    assert(!strcmp(coral_exit_label(false,cache_exit,sizeof(cache_exit)),"CACHE NO AMFI"));
    const char other[]="panic(cpu 1): CS_KILLED launchd_cache_loader[123] exited -- "
        "no exit reason available --\nlog: Unable to find AMFI";
    assert(!strcmp(coral_exit_label(false,other,sizeof(other)),"CACHE LOADER EXIT"));
    const char *bad_exit[]={
        "panic(cpu 0): example[24] exited -- Unable to find AMFI",
        "panic(cpu 0): text launchd_cache_loader[24] exited -- ",
        "panic(cpu 0): launchd_cache_loader[] exited -- ",
        "panic(cpu 0): launchd_cache_loader[1234567] exited -- ",
        "panic(cpu 0): launchd_cache_loader[24] exited --",
    };
    for (unsigned i=0;i<sizeof(bad_exit)/sizeof(*bad_exit);++i)
        assert(!coral_critical_detail(bad_exit[i],strlen(bad_exit[i])));
    for (size_t len=1;len<sizeof(cache_exit);++len) {
        char *partial=malloc(len);
        assert(partial);
        memcpy(partial,cache_exit,len);
        (void)coral_critical_detail(partial,len);
        free(partial);
    }
    assert(coral_panic_site(assertion,sizeof(assertion)-1,site));
    assert(!strcmp(site,"RECOUNT.C 585"));
    assert(!coral_panic_task(assertion,sizeof(assertion),task,name));
    assert(!coral_panic_site(NULL,0,site));
    assert(!coral_panic_task(NULL,0,task,name));
    const char *invalid[]={
        "example.c:11", "panic(cpu 0): @unrelated.h:3",
        "panic(cpu 0): text @/private/path/name.c:88",
        "panic(cpu 0): text @name.c:3x",
        "panic(cpu 0): text @name.txt:1",
        "panic(cpu 0): text @name.c:1234567",
        "panic(cpu 0): text @name.c:0",
        "panic(cpu 0): text @file_name_larger_than_the_screen.c:1",
        "panic(cpu 0): text\nmisleading @foo.c:1",
        "panic(cpu 0): text\nPanicked task 0: 4 threads: pid 1223344: name",
        "panic(cpu 0): text\nPanicked task 0:\n1 threads: pid 1: name"
    };
    for (unsigned i=0; i<sizeof(invalid)/sizeof(*invalid); i++) {
        assert(!coral_panic_site(invalid[i],strlen(invalid[i]),site) && !*site);
        assert(!coral_panic_task(invalid[i],strlen(invalid[i]),task,name) && !*task);
    }
    // Copy every possible truncated buffer so ASan sees its true extent.
    for (size_t len=1; len<sizeof(report); ++len) {
        char *partial=malloc(len);
        assert(partial);
        memcpy(partial,report,len);
        (void)coral_panic_site(partial,len,site);
        (void)coral_panic_task(partial,len,task,name);
        free(partial);
    }
    return 0;
}
