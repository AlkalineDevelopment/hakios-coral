// SPDX-License-Identifier: MIT
// The loader already frames console messages. Only classify complete lines.
// Runs under the existing log lock with interrupts masked.
#pragma once
enum coral_boot_event {
    CORAL_MOUNTS = 1u, CORAL_BANNER = 2u, CORAL_CACHE = 4u, CORAL_EARLY = 8u,
    CORAL_SHUTDOWN = 16u, CORAL_JOB_EXIT = 32u, CORAL_RUNNINGBOARD = 64u,
    CORAL_BACKBOARD = 128u, CORAL_SPRINGBOARD = 256u,
};

static inline const char *coral_shutdown_label(unsigned seen)
{
    if (seen&CORAL_RUNNINGBOARD) return "CRASH RUNNINGBOARDD";
    if (seen&CORAL_BACKBOARD) return "CRASH BACKBOARDD";
    if (seen&CORAL_SPRINGBOARD) return "CRASH SPRINGBOARD";
    if (seen&CORAL_JOB_EXIT) return "CRITICAL JOB EXIT";
    if (seen&CORAL_SHUTDOWN) return "LAUNCHD SHUTDOWN";
    return NULL;
}

// No raw log text, addresses or device identifiers go to the diagnostic.
// The panic buffer is length-delimited and may include embedded zero bytes.
static inline bool coral_span_has(const char *buf, size_t n, const char *word)
{
    size_t len=strlen(word);
    if (!buf || !len || len>n) return false;
    for (size_t i=0; i<=n-len; ++i)
        if (buf[i]==word[0] && !memcmp(buf+i,word,len)) return true;
    return false;
}

static inline const char *coral_exit_label(bool timer, const char *buf, size_t n)
{
    if (timer) return "TIMED RESET";
    if (!coral_span_has(buf,n,"panic(cpu")) return "XNU RETURN";
    if (coral_span_has(buf,n,"initproc exited")) return "PANIC INIT EXIT";
    if (coral_span_has(buf,n,"watchdog timeout")) return "PANIC WATCHDOG";
    if (coral_span_has(buf,n,"recount.c:")) return "PANIC RECOUNT";
    if (coral_span_has(buf,n,"Kernel data abort")) return "PANIC DATA ABORT";
    if (coral_span_has(buf,n,"Assertion failed")) return "PANIC ASSERT";
    return "XNU PANIC";
}

// Zero marks an empty slot. Store the first six distinct block IDs plus one.
// The APFS geometry limits block numbers to well below UINT64_MAX.
#define CORAL_MISS_SLOTS 6
static inline void coral_note_miss(uint64_t *slots, uint64_t block)
{
    for (unsigned i=0; i<CORAL_MISS_SLOTS; i++) {
        uint64_t old=0;
        if (__atomic_compare_exchange_n(&slots[i],&old,block+1,false,
                                        __ATOMIC_RELAXED,__ATOMIC_RELAXED) || old==block+1) break;
    }
}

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
        if (coral_line_has(line,"<Critical>: rebooting due to critical process crashes: ")) {
            unsigned mask=CORAL_JOB_EXIT|CORAL_SHUTDOWN;
            if (coral_line_has(line,"crashes: runningboardd")) return mask|CORAL_RUNNINGBOARD;
            if (coral_line_has(line,"crashes: backboardd")) return mask|CORAL_BACKBOARD;
            if (coral_line_has(line,"crashes: SpringBoard")) return mask|CORAL_SPRINGBOARD;
            return mask;
        }
        if (coral_line_has(line,"(shutdown) <Notice>: shutdown ")) return CORAL_SHUTDOWN;
    }
    return 0;
}
