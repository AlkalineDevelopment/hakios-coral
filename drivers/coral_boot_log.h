// SPDX-License-Identifier: MIT
// The loader already frames console messages. Only classify complete lines.
// Runs under the existing log lock with interrupts masked.
#pragma once

// Stamp the first request and subsequent reply per process role. Each
// field uses elapsed seconds plus one so zero still means unobserved.
enum { CORAL_LOG_BB, CORAL_LOG_SB, CORAL_LOG_DAEMON, CORAL_LOG_ROLES };
// These words only gain fields. Once every eligible role for a message
// direction has its timestamp, no later message can affect the sample.
static inline bool coral_log_pending(const unsigned *timing,bool reply,bool outgoing)
{
    unsigned mask=reply ? 0xffff0000u : 0xffffu;
    if (outgoing==reply)
        return !(__atomic_load_n(&timing[CORAL_LOG_DAEMON],__ATOMIC_RELAXED)&mask);
    return !(__atomic_load_n(&timing[CORAL_LOG_BB],__ATOMIC_RELAXED)&mask) ||
           !(__atomic_load_n(&timing[CORAL_LOG_SB],__ATOMIC_RELAXED)&mask);
}

static inline void coral_log_sample(unsigned timing[CORAL_LOG_ROLES],
                                    const char *name, bool reply, bool outgoing, unsigned seconds)
{
    if (!name || seconds>=65535) return;
    unsigned role;
    if (!strcmp(name,"backboardd")) role=CORAL_LOG_BB;
    else if (!strcmp(name,"SpringBoard")) role=CORAL_LOG_SB;
    else if (!strcmp(name,"logd")) role=CORAL_LOG_DAEMON;
    else return;
    if ((outgoing==reply)!=(role==CORAL_LOG_DAEMON)) return;
    unsigned *slot=&timing[role];
    unsigned word=__atomic_load_n(slot,__ATOMIC_RELAXED);
    if (reply ? (!word || (word>>16)!=0) : word!=0) return;
    unsigned next=word | ((seconds+1)<<(reply ? 16 : 0));
    __atomic_compare_exchange_n(slot,&word,next,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}

// The sampler knows only whether each task was in a process snapshot.
// Low bits retain earlier sightings, high bits describe the latest sample.
static inline unsigned coral_setup_task(const char *name)
{
    if (!strcmp(name,"com.apple.datamigrator")) return 1;
    if (!strcmp(name,"Setup")) return 2;
    if (!strcmp(name,"PreBoard")) return 4;
    return 0;
}

static inline unsigned coral_service_mask(const char *name)
{
    static const char *const names[]={
        "runningboardd", "accessoryd", "logd", "logd_helper",
        "watchdogd", "thermalmonitord", "transparencyd", "deleted"
    };
    if (name) for (unsigned i=0; i<8; ++i) if (!strcmp(name,names[i])) return 1u<<i;
    return 0;
}

// Record if each service appeared and whether it was in the last sample.
static inline unsigned coral_service_update(unsigned prior, unsigned sample)
{
    return ((prior|sample)&255) | ((sample&255)<<8);
}

static inline void coral_service_label(unsigned sample, char out[24])
{
    memcpy(out,"R0 A0 L0 H0 W0 T0 X0 D0",24);
    for (unsigned i=0; i<8; ++i)
        out[3*i+1]+=(sample&(256u<<i)) ? 2 : (sample>>i)&1;
}

static inline unsigned coral_setup_update(unsigned previous, unsigned now)
{
    return ((previous|now)&7) | ((now&7)<<3);
}

static inline unsigned coral_setup_state(unsigned sample, unsigned bit)
{
    return (sample&(bit<<3)) ? 2 : (sample&bit) ? 1 : 0;
}

static inline void coral_setup_label(unsigned sample, char out[12])
{
    memcpy(out,"DM0 SU0 PB0",12);
    for (unsigned i=0; i<3; ++i)
        out[2+4*i]+=(char)coral_setup_state(sample,1u<<i);
}

// The presenter and the diagnostic refresh can both be active during
// handoff. At shutdown, never wait on either from a stopped CPU.
#define CORAL_PANEL_CLOSED (1u<<31)
static inline bool coral_panel_enter(unsigned *users)
{
    unsigned state=__atomic_load_n(users,__ATOMIC_ACQUIRE);
    do {
        if (state&CORAL_PANEL_CLOSED) return false;
    } while (!__atomic_compare_exchange_n(users,&state,state+1,false,
                                           __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE));
    return true;
}

static inline void coral_panel_leave(unsigned *users)
{
    __atomic_fetch_sub(users,1,__ATOMIC_RELEASE);
}

static inline bool coral_panel_finish(unsigned *users)
{
    return __atomic_fetch_or(users,CORAL_PANEL_CLOSED,__ATOMIC_ACQ_REL)==0;
}

enum coral_boot_event {
    CORAL_MOUNTS = 1u, CORAL_BANNER = 2u, CORAL_CACHE = 4u, CORAL_EARLY = 8u,
    CORAL_SHUTDOWN = 16u, CORAL_JOB_EXIT = 32u, CORAL_RUNNINGBOARD = 64u,
    CORAL_BACKBOARD = 128u, CORAL_SPRINGBOARD = 256u,
    CORAL_LOGD = 512u, CORAL_WATCHDOGD = 1024u,
    CORAL_APPS = 2048u, CORAL_SETUP_PREFS = 4096u, CORAL_CURRENT_DATA = 8192u,
    CORAL_HOST_UUID = 16384u, CORAL_HOST_MISSING = 32768u,
    CORAL_MIGRATION_SEEDED = 65536u, CORAL_DISPLAY_CONFIGURED = 131072u,
    CORAL_POWERLOG_WRITTEN = 262144u, CORAL_POWERLOG_ATTEMPT = 524288u,
    CORAL_DATA_NEW = 1048576u, CORAL_DATA_REUSED = 2097152u,
    CORAL_WD_VOLATILE = 4194304u, CORAL_WD_OBSERVED = 8388608u,
};

static inline const char *coral_shutdown_label(unsigned seen)
{
    if (seen&CORAL_RUNNINGBOARD) return "CRASH RUNNINGBOARDD";
    if (seen&CORAL_BACKBOARD) return "CRASH BACKBOARDD";
    if (seen&CORAL_SPRINGBOARD) return "CRASH SPRINGBOARD";
    if (seen&CORAL_LOGD) return "CRASH LOGD";
    if (seen&CORAL_WATCHDOGD) return "CRASH WATCHDOGD";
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

// Critical processes may have longer names than the task display field.
// Match the kernel's first-line exit format, never infer an identity from
// the PID or a mention in the subsequent panic log.
static inline const char *coral_critical_detail(const char *buf,size_t n)
{
    static const char loader[]="launchd_cache_loader[";
    const char *p=coral_find_span(buf,n,"panic(cpu ");
    if (!p) return NULL;
    const char *limit=p;
    while (limit<buf+n && limit-p<1024 && *limit && *limit!='\n' && *limit!='\r') ++limit;
    p=coral_find_span(p,(size_t)(limit-p),"): ");
    if (!p) return NULL;
    p+=3;
    while (p<limit && *p==' ') ++p;
    if ((size_t)(limit-p)>=10 && !memcmp(p,"CS_KILLED ",10)) p+=10;
    if ((size_t)(limit-p)<sizeof(loader) || memcmp(p,loader,sizeof(loader)-1)) return NULL;
    p+=sizeof(loader)-1;
    const char *digits=p;
    while (p<limit && *p>='0' && *p<='9') ++p;
    if (p==digits || p-digits>6 || limit-p<12 || memcmp(p,"] exited -- ",12)) return NULL;
    if (coral_span_has(p,(size_t)(limit-p),"Unable to find AMFI")) return "CACHE NO AMFI";
    return "CACHE LOADER EXIT";
}

// A PID 1 panic does not necessarily name the process that failed. Report
// only keywords found in the bounded first line, never the message itself.
static inline unsigned coral_launchd_hint(const char *buf, size_t n)
{
    static const char prefix[]="userspace panic: ";
    static const char *const words[]={
        "crash", "critical", "timeout", "watchdog", "thermalmonitord", "backboardd",
        "SpringBoard", "runningboardd", "logd", "accessoryd", "transparencyd",
        "memory", "shutdown", "initproc", "failed", "(null)"
    };
    const char *msg=coral_find_span(buf,n,prefix);
    if (!msg) return 0;
    msg+=sizeof(prefix)-1;
    size_t len=0;
    while (msg+len<buf+n && len<512 && msg[len] && msg[len]!='\n' && msg[len]!='\r') ++len;
    unsigned hint=(unsigned)len<<16;
    for (unsigned i=0; i<16; ++i)
        if (coral_span_has(msg,len,words[i])) hint|=1u<<i;
    return hint;
}

// Restrict the diagnosis to the first job in launchd's crash report.
// A later line can mention an unrelated service. Keep no free-form text.
static inline unsigned coral_crash_job(const char *buf, size_t n)
{
    static const char prefix[]="critical process crashes: ";
    const char *job=coral_find_span(buf,n,prefix);
    if (!job) return 0;
    job+=sizeof(prefix)-1;
    size_t left=(size_t)(buf+n-job);
    if (left>=10 && !memcmp(job,"com.apple.",10)) {
        job+=10;
        left-=10;
    }
    static const struct { const char *name; unsigned bit; } jobs[]={
        {"runningboardd",CORAL_RUNNINGBOARD}, {"backboardd",CORAL_BACKBOARD},
        {"SpringBoard",CORAL_SPRINGBOARD}, {"logd",CORAL_LOGD},
        {"watchdogd",CORAL_WATCHDOGD},
    };
    for (unsigned i=0; i<sizeof(jobs)/sizeof(jobs[0]); i++) {
        size_t len=strlen(jobs[i].name);
        if (left<len || memcmp(job,jobs[i].name,len)) continue;
        char c=left==len ? 0 : job[len];
        if (!c || c==' ' || c=='\r' || c=='\n' || c==',' || c=='[')
            return CORAL_JOB_EXIT|jobs[i].bit;
    }
    return CORAL_JOB_EXIT;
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
    const char *critical=coral_critical_detail(buf,n);
    if (critical) return critical;
    if (coral_span_has(buf,n,"initproc exited")) return "PANIC INIT EXIT";
    if (coral_span_has(buf,n,"Coral missed a watchdogd heartbeat")) return "PANIC WD TIMEOUT";
    if (coral_span_has(buf,n,"watchdogd reported an expired service backboardd")) return "PANIC WD BACKBOARD";
    if (coral_span_has(buf,n,"watchdogd reported an expired service SpringBoard")) return "PANIC WD SPRINGBOARD";
    if (coral_span_has(buf,n,"watchdogd reported an expired service runningboardd")) return "PANIC WD RUNNINGBD";
    if (coral_span_has(buf,n,"watchdogd reported an expired service thermalmonitord")) return "PANIC WD THERMAL";
    if (coral_span_has(buf,n,"watchdogd reported an expired service")) return "PANIC WD SERVICE";
    if (coral_span_has(buf,n,"watchdog timeout")) return "PANIC WATCHDOG";
    const char *user=coral_find_span(buf,n,"userspace panic: ");
    if (user) {
        size_t len=0;
        while (user+len<buf+n && len<512 && user[len] && user[len]!='\n' && user[len]!='\r')
            ++len;
        const char *job=coral_shutdown_label(coral_crash_job(user,len));
        return job ? job : "USERSPACE PANIC";
    }
    if (coral_span_has(buf,n," -- exit reason namespace ")) return "PANIC PROCESS EXIT";
    if (coral_span_has(buf,n," -- no exit reason available --")) return "PANIC PROCESS EXIT";
    if (coral_span_has(buf,n,"unexpected SIGKILL")) return "PANIC SIGKILL";
    if (coral_span_has(buf,n,"recount.c:")) return "PANIC RECOUNT";
    if (coral_span_has(buf,n,"Kernel data abort")) return "PANIC DATA ABORT";
    if (coral_span_has(buf,n,"Assertion failed")) return "PANIC ASSERT";
    return "XNU PANIC";
}

// Keep a specific text diagnosis. If XNU could not finish the report,
// the watchdog's own panic path can still identify its first failure.
static inline const char *coral_final_label(bool timer,const char *buf,size_t n,
                                            bool active,const char *failure)
{
    const char *reason=coral_exit_label(timer,buf,n);
    if (failure && (!strcmp(reason,"XNU RETURN") || !strcmp(reason,"XNU PANIC")))
        return failure;
    if (active && !strcmp(reason,"XNU RETURN")) return "PANIC NO HEADER";
    return reason;
}

// Zero marks an empty slot. Store distinct block IDs plus one.
// The APFS geometry limits block numbers to well below UINT64_MAX.
#define CORAL_MISS_LABELS 6
#define CORAL_MISS_PREVIEW 60
#define CORAL_MISS_SLOTS 120
// One camera-readable row holds two 22-bit page IDs, each with an eight
// bit check digit bound to the slot. The 24B156 disk has 3,776,000 pages.
static inline uint32_t coral_miss_word(uint64_t id, unsigned slot)
{
    if (!id || id >= (1u<<22) || slot>=CORAL_MISS_SLOTS) return 0;
    unsigned value=(unsigned)id;
    return (value<<8) | ((value+slot*17u)%251u);
}

static inline void coral_note_miss(uint64_t *slots, uint64_t block)
{
    for (unsigned i=0; i<CORAL_MISS_SLOTS; i++) {
        uint64_t old=0;
        if (__atomic_compare_exchange_n(&slots[i],&old,block+1,false,
                                        __ATOMIC_RELAXED,__ATOMIC_RELAXED) || old==block+1) break;
    }
}

// A direct read can run in the caller's context. Asynchronous faults can
// instead arrive on a kernel thread. Leave those unattributed.
static inline void coral_note_service_read(unsigned first[3], const char *task, uint64_t block)
{
    if (!task || block>=3776000u) return;
    unsigned index;
    if (!strcmp(task,"backboardd")) index=0;
    else if (!strcmp(task,"SpringBoard")) index=1;
    else if (!strcmp(task,"thermalmonitord")) index=2;
    else return;
    unsigned none=0;
    __atomic_compare_exchange_n(&first[index],&none,(unsigned)block+1,false,
                                __ATOMIC_RELAXED,__ATOMIC_RELAXED);
}

// HakiOS exit_with_reason() already sends signalled exits with a reason to
// loader_log_line(). This is a diagnostic hint, never a supervision input.
// Retain just PID, signal and OS_REASON namespace, never code or caller PC.
enum { CORAL_EXIT_SERVICES=6 };
static const char *const coral_exit_tags[CORAL_EXIT_SERVICES]={"BB","SB","RB","WD","LG","TM"};

static inline bool coral_exit_number(const char **cursor, unsigned max, unsigned *value)
{
    const char *p=*cursor;
    if (*p<'1' || *p>'9') return false;
    unsigned n=0;
    do {
        n=n*10+(unsigned)(*p++-'0');
        if (n>max) return false;
    } while (*p>='0' && *p<='9');
    *value=n;
    *cursor=p;
    return true;
}

static inline void coral_note_exit(unsigned slots[CORAL_EXIT_SERVICES], const char *line)
{
    if (strncmp(line,"exec: ",6)) return;
    static const char *const names[CORAL_EXIT_SERVICES]={
        "backboardd[","SpringBoard[","runningboardd[","watchdogd[","logd[","thermalmonitord["
    };
    static const char signal_text[]="] ends by signal ";
    static const char reason_text[]=", reason namespace ";
    const char *p=line+6;
    for (unsigned i=0; i<CORAL_EXIT_SERVICES; i++) {
        size_t len=strlen(names[i]);
        if (strncmp(p,names[i],len)) continue;
        p+=len;
        unsigned pid,sig,ns;
        if (!coral_exit_number(&p,99999,&pid) ||
            strncmp(p,signal_text,sizeof(signal_text)-1)) return;
        p+=sizeof(signal_text)-1;
        if (!coral_exit_number(&p,31,&sig) ||
            strncmp(p,reason_text,sizeof(reason_text)-1)) return;
        p+=sizeof(reason_text)-1;
        if (!coral_exit_number(&p,255,&ns) || strncmp(p," code ",6)) return;
        // A single atomic word keeps the first complete observation per job.
        unsigned empty=0;
        __atomic_compare_exchange_n(&slots[i],&empty,(pid<<13)|(sig<<8)|ns,false,
                                    __ATOMIC_RELAXED,__ATOMIC_RELAXED);
        return;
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
#ifdef CORAL_WD_TRIAL
    if (!strcmp(line,"CORAL WD OVERLAY PASS")) return CORAL_WD_VOLATILE;
#endif
    if (!strcmp(line,"CORAL POWERLOG PREFERENCES PASS")) return CORAL_POWERLOG_WRITTEN;
    if (!strcmp(line,"CORAL DATA REMOUNT PASS")) return CORAL_DATA_NEW;
    if (!strcmp(line,"CORAL DATA REOPEN PASS")) return CORAL_DATA_REUSED;
    // exec_log runs before exec_deny. This is an attempt, never proof
    // of a running process or of a successful client connection.
    if (!strcmp(line,"exec: PerfPowerServices started from /usr/libexec/PerfPowerServices") ||
        !strcmp(line,"exec: PerfPowerServices refused (boot-arg exec_deny)")) return CORAL_POWERLOG_ATTEMPT;
    if (!strcmp(line,"CORAL DISPLAY PROFILE PASS")) return CORAL_DISPLAY_CONFIGURED;
    if (!strcmp(line,"CORAL APP ALIASES 50 PASS")) return CORAL_APPS;
    if (!strcmp(line,"CORAL SETUP PREFERENCES PASS")) return CORAL_SETUP_PREFS;
    if (!strcmp(line,"CORAL STAGE fresh var version ready")) return CORAL_CURRENT_DATA;
    if (!strcmp(line,"CORAL STAGE migration result seeded")) return CORAL_MIGRATION_SEEDED;
    if (!strcmp(line,"CORAL HOST UUID PASS")) return CORAL_HOST_UUID;
    if (!strcmp(line,"CORAL HOST UUID UNAVAILABLE")) return CORAL_HOST_MISSING;
    if (!strcmp(line,"CORAL VOLUMES stage=7 error=0 readonly=3 matched=15 total=15 bytes=9160110"))
        return CORAL_MOUNTS;
    if (!strcmp(line,"Cache sent to launchd successfully")) return CORAL_CACHE;
    if (!strncmp(line,"com.apple.xpc.launchd|",22)) {
        if (coral_line_has(line,"<Notice>: Darwin Bootstrapper Version ")) return CORAL_BANNER;
        if (coral_line_has(line,"(boot) <Notice>: Early boot complete. Continuing system boot."))
            return CORAL_EARLY;
        if (coral_line_has(line,"<Critical>: rebooting due to critical process crashes: ")) {
            return CORAL_SHUTDOWN|coral_crash_job(line,strlen(line));
        }
        if (coral_line_has(line,"(shutdown) <Notice>: shutdown ")) return CORAL_SHUTDOWN;
    }
    return 0;
}
