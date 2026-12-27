// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../drivers/coral_boot_log.h"
#include "../drivers/coral_heartbeat.h"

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

int main(void)
{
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
    for (unsigned n=0; n<12; ++n) {
        coral_note_miss(misses,n);
        coral_note_miss(misses,n);
    }
    for (unsigned i=0; i<CORAL_MISS_SLOTS; ++i) assert(misses[i]==i+1);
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
