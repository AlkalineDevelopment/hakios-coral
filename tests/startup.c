// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "../drivers/coral_boot_log.h"

int main(void)
{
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
    return 0;
}
