// SPDX-License-Identifier: MIT
// The loader already frames console messages. Only classify complete lines.
// Runs under the existing log lock with interrupts masked.
#pragma once
enum coral_boot_event {
    CORAL_MOUNTS = 1u, CORAL_BANNER = 2u, CORAL_CACHE = 4u, CORAL_EARLY = 8u,
};

static inline bool coral_line_has(const char *line, const char *word)
{
    while (*line) {
        const char *p=line++, *q=word;
        while (*q && *p==*q) { p++; q++; }
        if (!*q) return true;
    }
    return false;
}

static inline unsigned coral_boot_event_for(const char *line)
{
    if (!strcmp(line,"CORAL VOLUMES stage=7 error=0 readonly=3 matched=15 total=15 bytes=9160110"))
        return CORAL_MOUNTS;
    if (!strcmp(line,"Cache sent to launchd successfully")) return CORAL_CACHE;
    if (!strncmp(line,"com.apple.xpc.launchd|",22)) {
        if (coral_line_has(line,"<Notice>: Darwin Bootstrapper Version ")) return CORAL_BANNER;
        if (coral_line_has(line,"(boot) <Notice>: Early boot complete. Continuing system boot."))
            return CORAL_EARLY;
    }
    return 0;
}
