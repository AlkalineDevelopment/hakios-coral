// SPDX-License-Identifier: MIT
// Read all bytes of selected files from the mounted volumes. CRC32 compares
// transfers with the Mac. It is not a code signature or a trust decision.
#include <init.h>
#include "volumes.h"
#ifdef CORAL_MONITOR
#include "monitor.h"
_Static_assert(CORAL_HOLD==MONITOR_SECONDS, "monitor reset interval");
#endif

struct file_check { const char *path; unsigned bytes, crc;
#ifdef CORAL_REWRITE
    unsigned rewritten;
#endif
};
#include "ios_files.h"

static struct volume_result result;
#ifdef CORAL_REWRITE
static unsigned rewriting;
#endif
#ifdef CORAL_BENCH
extern unsigned run_benchmark(void);
#endif
static uint32_t table[256];
static unsigned char buffer[32768];

struct mount64 {
    uint32_t block_size, io_size;
    uint64_t counts[5];
    uint32_t fsid[2], fields[4]; // owner, type, flags, subtype
    char type[16], path[1024], source[1024];
    uint32_t reserved[8];
};
_Static_assert(sizeof(struct mount64)==2168, "Darwin statfs64");

#ifdef CORAL_WD_TRIAL
// Check the mount before creating anything, then check the open fd
// before the first write. Never put the comparison plist on APFS.
int trial_ramfs(const char *path,long fd)
{
    struct mount64 m;
    long err=fd<0 ? syscall6(345 /* statfs64 */,(long)path,(long)&m,0,0,0,0) :
                    syscall6(346 /* fstatfs64 */,fd,(long)&m,0,0,0,0);
    return !err && (m.fields[2]&0x20) && same(m.type,"ramfs") && same(m.path,path);
}
#endif

static void report_volumes(unsigned step, unsigned error)
{
    say("CORAL VOLUMES stage="); say_number(step);
    say(" error="); say_number(error);
    say(" readonly="); say_number(result.mounted);
    say(" matched="); say_number(result.matched);
    say(" total="); say_number(result.checked);
    say(" bytes="); say_number(result.bytes); say("\n");
}

static void finish_volumes(unsigned step, unsigned error) __attribute__((noreturn));
static void finish_volumes(unsigned step, unsigned error)
{
    result.error=error;
    result.stage=step;
    report_volumes(step,error);
#if defined(CORAL_SPARSE) || defined(CORAL_DSU)
    sleep_us(1500000);
#ifdef CORAL_DSU
    result.hold=CORAL_HOLD;
#else
    result.hold=error ? 6 : CORAL_HOLD;
#endif
    if (show_volumes(&result)) say("CORAL IOSURFACE SWAP PASS\n");
    else {
        say("CORAL IOSURFACE FAILED\n");
        result.hold=6;
        error=1;
    }
    // Keep the duration in one console write so a framebuffer message
    // on another CPU cannot split the numeric field.
    char timing[48];
    size_t offset=append(timing,0,sizeof(timing),"CORAL HOLD seconds=");
    offset=append_number(timing,offset,sizeof(timing),result.hold);
    append(timing,offset,sizeof(timing),"\n");
    say(timing);
#endif
    say(error ? "CORAL VOLUMES FAILED\n" : "CORAL VOLUMES PASS\n");
#if defined(CORAL_SPARSE) || defined(CORAL_DSU)
#ifdef CORAL_MONITOR
    if (!error) {
        int success=run_monitor(&result);
        say(success ? "CORAL MONITOR PASS\n" : "CORAL MONITOR FAILED\n");
    } else
#endif
    sleep_us((int64_t)result.hold*1000000);
    say("CORAL RESET REQUEST\n");
    const char *name="kern.hakios.restart_phone";
    int request=1;
    long err=syscall6(SYS_sysctlbyname,(long)name,(long)length(name),0,0,
                      (long)&request,sizeof(request));
    say("CORAL RESET FAILED "); say_error(err); say("\n");
#endif
    for (;;) sleep_us(1000000);
}

void volume_error(long error)
{
    finish_volumes(1,error<0 ? (unsigned)-error : 1);
}

static void check_mounts(void)
{
    static struct mount64 mounts[16];
    const char *paths[]={"/","/private/preboot/Cryptexes/OS","/private/preboot/Cryptexes/App"};
    long n=syscall6(347 /* getfsstat64 */,(long)mounts,sizeof(mounts),1,0,0,0);
    if (n<3 || n>16) finish_volumes(2,1);
#ifdef CORAL_DATA
    unsigned writable=0;
    for (long j=0;j<n;j++) {
        struct mount64 *m=&mounts[j];
        m->path[1023]=m->type[15]=0;
        if (!same(m->path,"/private/var")) continue;
        if (!same(m->type,"apfs") || (m->fields[2]&1)) finish_volumes(2,8);
        ++writable;
    }
    if (writable!=1) finish_volumes(2,9);
#endif
    for (unsigned i=0;i<3;i++) {
        unsigned found=0;
        for (long j=0;j<n;j++) {
            struct mount64 *m=&mounts[j];
            m->path[1023]=m->type[15]=0;
            if (!same(m->path,paths[i])) continue;
            say("CORAL APFS "); say(m->path); say(" "); say(m->type);
            say(" flags="); say_number(m->fields[2]); say("\n");
            if (!same(m->type,"apfs") || !(m->fields[2]&1)) finish_volumes(2,2+i);
            ++found;
        }
        if (found!=1) finish_volumes(2,5+i);
        ++result.mounted;
    }
}

static uint32_t feature(const char *name)
{
    uint32_t value=0;
    size_t room=sizeof(value);
    long err=syscall6(SYS_sysctlbyname,(long)name,(long)length(name),(long)&value,(long)&room,0,0);
    if (err || room!=sizeof(value)) finish_volumes(3,err<0 ? (unsigned)-err : 1);
    return value;
}

static void get_text(const char *name, char *out, size_t size)
{
    size_t n=size;
    if (syscall6(SYS_sysctlbyname,(long)name,(long)length(name),(long)out,(long)&n,0,0) ||
        !n || n>size || out[n-1]!=0) finish_volumes(3,3);
}

// Check whole tokens and reject conflicting or repeated keys. XNU reports
// the RAM root separately, so storage is checked through the mounts.
static int has_arg(const char *line, const char *arg)
{
    size_t prefix=0, want=length(arg);
    while (prefix<want && arg[prefix]!='=') prefix++;
    unsigned matches=0;
    while (*line) {
        while (*line==' ') line++;
        const char *at=line;
        while (*line && *line!=' ') line++;
        size_t n=(size_t)(line-at);
        if (n<prefix || !bytes_same(at,arg,prefix) || (n>prefix && at[prefix]!='=')) continue;
        if (n!=want || !bytes_same(at,arg,want)) return 0;
        matches++;
    }
    return matches==1;
}

static void check_profile(void)
{
    char board[64], soc[64], args[1024];
    get_text("hw.board.name",board,sizeof(board));
    get_text("hw.board.soc",soc,sizeof(soc));
    get_text("kern.bootargs",args,sizeof(args));
    unsigned active=feature("hw.activecpu");
    say("CORAL PROFILE board="); say(board); say(" soc="); say(soc);
    say(" active="); say_number(active); say("\n");
#if defined(CORAL_SPARSE) || defined(CORAL_DSU)
    result.profile=feature("kern.hakios.coral_profile");
    say("CORAL KERNEL mask="); say_number(result.profile); say("\n");
#ifdef CORAL_DSU
    const unsigned expected=143; // 1+2+4+8 and the dedicated read-only DSU driver
#elif defined(CORAL_VM_TRACE)
    const unsigned expected=95;  // read-only virtual storage, no phone storage
#else
    const unsigned expected=63;
#endif
    if (result.profile!=expected || !same(board,"coral") || !same(soc,"sm8150") || active!=8 ||
        !has_arg(args,"cpus=8") || !has_arg(args,"console_screen=1") ||
        !has_arg(args,"coral_first=7")
#ifdef CORAL_DSU
        || !has_arg(args,"coral_dsu=1")
#if defined(CORAL_RAM_STARTUP) || defined(CORAL_BENCH)
        || !has_arg(args,"coral_lmh=1")
        || !has_arg(args,"coral_skin=1") || !has_arg(args,"coral_fcc=1")
#if defined(CORAL_ACTIVE_CLOCKS) || defined(CORAL_BENCH)
        || !has_arg(args,"coral_osm=2")
#else
        || !has_arg(args,"coral_osm=3")
#endif
#endif
#ifdef CORAL_RAM_STARTUP
        || !has_arg(args,"coral_reset_after=0") || !has_arg(args,"coral_tsens=1")
        || !has_arg(args,"coral_fts=4") || !has_arg(args,"buttons=1") || !has_arg(args,"buttons_steps=5")
        || !has_arg(args,"coral_guard=1") || !has_arg(args,"coral_gauge=1")
#else
        || !has_arg(args,"coral_reset_after=180")
#ifdef CORAL_BENCH
        || !has_arg(args,"coral_bench=1") || !has_arg(args,"coral_qtest=1")
        || !has_arg(args,"coral_tsens=1") || !has_arg(args,"coral_gauge=1")
        || !has_arg(args,"coral_guard=1")
#endif
#endif
#else
        || !has_arg(args,"apfs_sparse=4194304")
#endif
        )
        finish_volumes(3,4);
#ifdef CORAL_REWRITE
    // The argument is the request, the sysctl is what the disk does.
    rewriting=feature("kern.hakios.coral_rewrite");
    if (rewriting>1 || !has_arg(args,rewriting ? "coral_rewrite=1" : "coral_rewrite=0")) finish_volumes(3,8);
    say("CORAL REWRITE "); say_number(rewriting); say("\n");
#endif
#ifdef CORAL_BENCH
    for (unsigned i=0;!feature("kern.hakios.coral_guard");i++) {
        if (i>=40) finish_volumes(3,7);
        sleep_us(100000);
    }
#endif
#ifdef CORAL_RAM_STARTUP
    if (!has_arg(args,"exec_deny=PerfPowerServices,driverkitd") ||
        !has_arg(args,"exec_env=backboardd:CA_DISABLE_ASYNCHRONOUS=1")) finish_volumes(3,6);
#ifdef CORAL_VM_TRACE
    if (!has_arg(args,"coral_reset_after=5400") || !has_arg(args,"serial=3") ||
        !has_arg(args,"virtio_blk=1")) finish_volumes(3,6);
#elif defined(CORAL_DSU)
    // Require an independent guard and a complete set of fresh readings.
    for (unsigned i=0;!feature("kern.hakios.coral_guard");i++) {
        if (i>=30) finish_volumes(3,7);
        sleep_us(100000);
    }
#else
    if (!has_arg(args,"coral_reset_after=420") && !has_arg(args,"coral_reset_after=0"))
        finish_volumes(3,6);
#endif
#endif
#else
    if (!same(board,"qemu-virt") || !same(soc,"qemu-virt") || active!=CORAL_GUEST_CPUS ||
        !has_arg(args,CORAL_GUEST_CPUS==8 ? "cpus=8" : "cpus=4") ||
        !has_arg(args,"virtio_blk=1")) finish_volumes(3,5);
#endif
    result.active=active;
}

#if defined(CORAL_SPARSE) || defined(CORAL_DSU)
static void check_cpu(void)
{
    uint32_t id=feature("kern.hakios.coral_isa");
    uint32_t cpu=feature("kern.hakios.coral_cpu");
    result.sampled=id&255;
    result.pa_address=(id>>8)&255;
    result.pa_generic=(id>>16)&255;
    result.first=(cpu>>24)&7;
    say("CORAL ISAR1 sampled="); say_number(result.sampled);
    say(" address="); say_number(result.pa_address);
    say(" generic="); say_number(result.pa_generic);
    say(" first="); say_number(result.first);
    say(" active="); say_number(result.active); say("\n");
    unsigned aff1=(cpu>>8)&255;
    if ((cpu>>31) || result.first!=7 || result.active!=8 ||
        result.sampled!=255 || (cpu&255)!=255 || ((cpu>>16)&255)!=8 ||
        (aff1!=255 && aff1!=1)) finish_volumes(3,2);
}
#endif

#ifdef CORAL_REWRITE
// One instruction in the largest code file, through APFS as dyld maps it.
static void check_rewrite(void)
{
    uint32_t word=0;
    long fd=syscall6(SYS_open,(long)CORAL_PROBE_FILE,0,0,0,0,0);
    if (fd<0) finish_volumes(4,(unsigned)-fd);
    long n=syscall6(153 /* pread */,fd,(long)&word,sizeof(word),(long)CORAL_PROBE_AT,0,0);
    if (syscall6(SYS_close,fd,0,0,0,0,0)) finish_volumes(6,2);
    if (n!=sizeof(word) || word!=(rewriting ? CORAL_PROBE_NOW : CORAL_PROBE_WAS)) finish_volumes(6,4);
}
#endif

static void compare_file(const struct file_check *f)
{
    say("CORAL CHECK "); say(f->path); say("\n");
    long fd=syscall6(SYS_open,(long)f->path,0,0,0,0,0);
    if (fd<0) finish_volumes(4,(unsigned)-fd);
    unsigned total=0;
    uint32_t crc=0xffffffff;
    for (;;) {
        long n=syscall6(SYS_read,fd,(long)buffer,sizeof(buffer),0,0,0);
        if (n<0) finish_volumes(5,(unsigned)-n);
        if (!n) break;
        if ((unsigned long)n>sizeof(buffer) || (unsigned)n>f->bytes-total) finish_volumes(6,1);
        total+=(unsigned)n;
        for (long i=0;i<n;i++) crc=(crc>>8)^table[(crc^buffer[i])&255];
    }
    if (syscall6(SYS_close,fd,0,0,0,0,0)) finish_volumes(6,2);
    unsigned expected=f->crc;
#ifdef CORAL_REWRITE
    if (rewriting) expected=f->rewritten;
#endif
    if (total!=f->bytes || ~crc!=expected) finish_volumes(6,3);
    result.bytes+=total;
    ++result.matched;
}

void check_volumes(void)
{
    result.checked=sizeof(files)/sizeof(files[0]);
    check_mounts();
    check_profile();
#if defined(CORAL_SPARSE) || defined(CORAL_DSU)
    check_cpu();
#endif
    say("CORAL PROFILE PASS\n");
    for (unsigned i=0;i<256;i++) {
        uint32_t r=i;
        for (unsigned k=0;k<8;k++) r=(r>>1)^((r&1) ? 0xedb88320u : 0);
        table[i]=r;
    }
    for (unsigned i=0;i<result.checked;i++) {
        compare_file(&files[i]);
        if (!i) {
            result.release=IOS_RELEASE;
            say("CORAL RELEASE "); say(result.release); say("\n");
        }
    }
#ifdef CORAL_REWRITE
    check_rewrite();
#endif
#ifdef CORAL_VMSTAT
    int fault=run_vmstat(&result);
    if (fault) finish_volumes(8,(unsigned)fault);
#endif
#ifdef CORAL_BENCH
    unsigned fault=run_benchmark();
    if (fault) finish_volumes(9,fault);
#endif
#ifdef CORAL_FULL_DISK
    report_volumes(7,0);
    say("CORAL VOLUMES PASS\n");
#else
    finish_volumes(7,0);
#endif
}
