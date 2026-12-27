// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdbool.h>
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
    return 0;
}
