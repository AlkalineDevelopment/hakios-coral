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
static inline const char *coral_find_span(const char *buf, size_t n, const char *word)
{
    size_t len=strlen(word);
    if (!buf || !len || len>n) return NULL;
    for (size_t i=0; i<=n-len; ++i)
        if (buf[i]==word[0] && !memcmp(buf+i,word,len)) return buf+i;
    return NULL;
}

static inline bool coral_span_has(const char *buf, size_t n, const char *word)
{
    return coral_find_span(buf,n,word)!=NULL;
}

// Accept XNU's " @file.c:line" suffix and the "file.c:line Assertion"
// prefix. Never copy a path, arbitrary panic text or a caller address.
#define CORAL_SITE_LENGTH 32
static inline bool coral_panic_site(const char *buf, size_t n, char out[CORAL_SITE_LENGTH])
{
    out[0]=0;
    const char *panic=coral_find_span(buf,n,"panic(cpu ");
    if (!panic) return false;
    const char *end=buf+n, *limit=panic;
    while (limit<end && limit-panic<2048 && *limit && *limit!='\n' && *limit!='\r') ++limit;
    const char *body=coral_find_span(panic,(size_t)(limit-panic),"): ");
    if (!body) return false;
    body+=3;
    const char *at=coral_find_span(body,(size_t)(limit-body)," @");
    const char *name=at ? at+2 : body;
    const char *p=name;
    while (p<limit && ((*p>='a' && *p<='z') || (*p>='A' && *p<='Z') ||
                       (*p>='0' && *p<='9') || *p=='_' || *p=='-')) ++p;
    if (p==name) return false;
    if (limit-p>=3 && p[0]=='.' && (p[1]=='c' || p[1]=='h' || p[1]=='s') && p[2]==':') p+=2;
    else if (limit-p>=5 && !memcmp(p,".cpp:",5)) p+=4;
    else return false;
    const char *colon=p++;
    const char *digits=p;
    while (p<limit && *p>='0' && *p<='9') ++p;
    if (p==digits || *digits=='0' || p-digits>6 || p-name>=CORAL_SITE_LENGTH ||
        (p<limit && *p!=' ')) return false;
    for (const char *s=name; s<p; ++s) {
        char c=*s;
        if (s==colon) c=' ';
        if (c>='a' && c<='z') c=(char)(c-'a'+'A');
        out[s-name]=c;
    }
    out[p-name]=0;
    return true;
}

// The task is the one current at the panic, not necessarily its cause.
static inline bool coral_panic_task(const char *buf, size_t n, char out[16], char name[17])
{
    out[0]=0;
    name[0]=0;
    const char *panic=coral_find_span(buf,n,"panic(cpu ");
    if (!panic) return false;
    const char *end=buf+n;
    const char *task=coral_find_span(panic,(size_t)(end-panic),"Panicked task ");
    if (!task) return false;
    const char *limit=task;
    while (limit<end && limit-task<160 && *limit && *limit!='\n' && *limit!='\r') ++limit;
    const char *pid=coral_find_span(task,(size_t)(limit-task),"threads: pid ");
    if (!pid) return false;
    pid+=sizeof("threads: pid ")-1;
    const char *p=pid;
    while (p<limit && *p>='0' && *p<='9') ++p;
    if (p==pid || p-pid>6 || p==limit || *p!=':') return false;
    memcpy(out,"TASK PID ",9);
    memcpy(out+9,pid,(size_t)(p-pid));
    out[9+(p-pid)]=0;
    // Only the short executable name in the kernel's task record. Never
    // copy a path, arguments or free-form text from a panic description.
    if (limit-p>2 && p[1]==' ' && limit-p<=18 && limit<end) {
        p+=2;
        for (const char *s=p; s<limit; s++) {
            char c=*s;
            if (c>='a' && c<='z') c=(char)(c-'a'+'A');
            if (!((c>='A' && c<='Z') || (c>='0' && c<='9') || c=='_' || c=='-' || c=='.')) {
                name[0]=0;
                return true;
            }
            name[s-p]=c;
        }
        name[limit-p]=0;
    }
    return true;
}

// ARM64 reports the return address of the panic call. Keep only the
// instruction index in the linked kernel. Never print a live address.
static inline bool coral_panic_index(uintptr_t base, uintptr_t end, uintptr_t caller, char out[16])
{
    out[0]=0;
    if (!base || caller<=base || caller>end || (caller-base)%4 || caller-base>64*1024*1024)
        return false;
    unsigned index=(unsigned)((caller-base)/4-1);
    char digits[8];
    unsigned count=0;
    do {
        digits[count++]=(char)('0'+index%10);
        index/=10;
    } while (index);
    memcpy(out,"SITE ",5);
    for (unsigned i=0; i<count; ++i) out[5+i]=digits[count-1-i];
    out[5+count]=0;
    return true;
}

static inline const char *coral_exit_label(bool timer, const char *buf, size_t n)
{
    if (timer) return "TIMED RESET";
    if (!coral_span_has(buf,n,"panic(cpu")) return "XNU RETURN";
    if (coral_span_has(buf,n,"initproc exited")) return "PANIC INIT EXIT";
    if (coral_span_has(buf,n,"watchdog timeout")) return "PANIC WATCHDOG";
    if (coral_span_has(buf,n,"userspace panic: ")) return "USERSPACE PANIC";
    if (coral_span_has(buf,n," -- exit reason namespace ")) return "PANIC PROCESS EXIT";
    if (coral_span_has(buf,n," -- no exit reason available --")) return "PANIC PROCESS EXIT";
    if (coral_span_has(buf,n,"unexpected SIGKILL")) return "PANIC SIGKILL";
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
