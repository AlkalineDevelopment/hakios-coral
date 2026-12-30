// SPDX-License-Identifier: MIT
// First process of a temporary RAM root. The optional vmstat test runs one child.
// A full-disk stage replaces itself with Apple's launchd after read checks.
#include <init.h>
#include "volumes.h"

#if defined(CORAL_MOUNT_ONLY) == defined(CORAL_FULL_DISK)
#error "Pick exactly one of the read test or launchd startup"
#endif

#if defined(CORAL_SPARSE) && defined(CORAL_DSU)
#error "Select a single system disk"
#endif
#if defined(CORAL_RAM_STARTUP) != ((defined(CORAL_SPARSE) || defined(CORAL_DSU)) && defined(CORAL_FULL_DISK))
#error "Phone launchd startup requires the writable data template"
#endif
#ifdef CORAL_DSU
#define SOURCE "/dev/rcoralsys"
#elif defined(CORAL_SPARSE)
#define SOURCE "/dev/rsp0"
#else
#define SOURCE "/dev/rvblk0"
#endif

static __attribute__((noreturn)) void stop(const char *what, long error)
{
    say("CORAL STAGE ERROR ");
    say(what);
    say(" ");
    say_error(error);
    say("\n");
    volume_error(error);
}

static void readonly_volume(const char *path, const char *device)
{
    long err=syscall6(167,(long)"apfs",(long)path,1,(long)device,0,0);
    if (err) stop(path,err);
    say("CORAL STAGE mounted "); say(path); say("\n");
}

static void directory(const char *path, unsigned mode, unsigned uid, unsigned gid)
{
    long err=syscall6(136,(long)path,mode,0,0,0,0);
    if (err && err!=-17) stop(path,err);
    if ((err=syscall6(16,(long)path,uid,gid,0,0,0))) stop(path,err);
    if ((err=syscall6(15,(long)path,mode,0,0,0,0))) stop(path,err);
}

#ifdef CORAL_RAM_STARTUP
struct var_entry {
    char path[128];
    unsigned mode, uid, gid, file, offset, length;
};
#include "var_template.inc"

static void restore_entry(const struct var_entry *e)
{
    if (!e->file) {
        directory(e->path,e->mode,e->uid,e->gid);
        return;
    }
    if (e->offset>sizeof(var_bytes) || e->length>sizeof(var_bytes)-e->offset)
        stop("template range",-22);
    long fd=syscall6(SYS_open,(long)e->path,0xa01,0600,0,0,0);
    if (fd<0) stop(e->path,fd);
    unsigned at=0;
    while (at<e->length) {
        long n=syscall6(SYS_write,fd,(long)(var_bytes+e->offset+at),e->length-at,0,0,0);
        if (n<=0 || n>e->length-at) stop(e->path,n<0?n:-5);
        at+=(unsigned)n;
    }
    long err=syscall6(SYS_close,fd,0,0,0,0,0);
    if (err) stop(e->path,err);
    if ((err=syscall6(16,(long)e->path,e->uid,e->gid,0,0,0))) stop(e->path,err);
    if ((err=syscall6(15,(long)e->path,e->mode,0,0,0,0))) stop(e->path,err);
}
#endif

#ifdef CORAL_DATA
#include "../drivers/coral_data_report.h"
static unsigned data_fresh;
static const char data_ready[]="/private/var/.coral-data";
static const char data_tag[]="coral-data-v1";
// Inspect metadata once before launchd. A new template, a pending request
// and existing preferences are different things. Do not read or seed values.
static void data_inventory(void)
{
    static const char *const names[]={
        "/private/var/datamigrator/migrate",
        "/private/var/mobile/Library/Preferences/com.apple.migration.plist",
        "/private/var/mobile/Library/Preferences/com.apple.DataMigration.plist",
        "/private/var/root/Library/Preferences/com.apple.migration.plist"
    };
    char line[]="CORAL VAR 0000\n";
    for (unsigned i=0;i<4;i++) {
        struct stat64_head st={0};
        long err=syscall6(340 /* lstat64 */,(long)names[i],(long)&st,0,0,0,0);
        line[10+i]=err==-2 ? '0' : err || (st.mode&0170000)!=0100000 ? '3' :
                   st.size ? '2' : '1';
    }
    say(line);
}
static void data_mount(void)
{
    long err=syscall6(167,(long)"apfs",(long)"/private/var",0,(long)"/dev/coraldata,rw",0,0);
    if (err) stop("mount APFS Data",err);
}

static void data_check(void)
{
    char b[sizeof(data_tag)+1];
    long fd=syscall6(SYS_open,(long)data_ready,0x100 /* O_NOFOLLOW */,0,0,0,0);
    if (fd<0) stop("data marker missing",fd);
    long n=syscall6(SYS_read,fd,(long)b,sizeof(b),0,0,0);
    if (n!=sizeof(data_tag) || syscall6(SYS_close,fd,0,0,0,0,0)) stop("data marker read",-5);
    for (unsigned i=0;i<sizeof(data_tag);i++) if (b[i]!=data_tag[i]) stop("data marker",-5);
}

// The marker declares a complete directory template only. iOS owns all
// migration progress and decides whether to reuse its databases.
static void data_finish(void)
{
    if (!data_fresh) return;
    long fd=syscall6(SYS_open,(long)data_ready,0xa01,0600,0,0,0);
    if (fd<0) stop("data marker create",fd);
    long n=syscall6(SYS_write,fd,(long)data_tag,sizeof(data_tag),0,0,0);
    if (n!=sizeof(data_tag) || syscall6(95,fd,0,0,0,0,0) ||
        syscall6(SYS_close,fd,0,0,0,0,0)) stop("data marker sync",-5);
    long err=syscall6(159,(long)"/private/var",0,0,0,0,0);
    if (err) stop("unmount APFS Data",err);
    data_mount();
    data_check();
    say("CORAL DATA REMOUNT PASS\n");
}
#endif

static void writable_var(void)
{
#ifdef CORAL_DATA
    const char *key="kern.hakios.coral_data";
    struct coral_data_report r={0};
    size_t len=sizeof(r);
    long err=syscall6(SYS_sysctlbyname,(long)key,(long)length(key),(long)&r,(long)&len,0,0);
    if (err || len!=sizeof(r) || r.code || (r.state!=1 && r.state!=2)) stop("data state",-5);
    data_mount();
    data_fresh=r.state==1;
    if (!data_fresh) {
        data_check();
        say("CORAL DATA REOPEN PASS\n");
        return;
    }
#else
    long err=syscall6(167,(long)"ramfs",(long)"/private/var",0,0,0,0);
    if (err) stop("mount var",err);
#endif
#ifdef CORAL_RAM_STARTUP
    for (unsigned i=0; i<sizeof(var_entries)/sizeof(var_entries[0]); ++i)
        restore_entry(&var_entries[i]);
    directory("/private/var/mobile/tmp",0700,501,501);
    say("CORAL STAGE data template ready\n");
#else
    directory("/private/var/tmp",01777,0,0);
    directory("/private/var/run",0775,0,1);
    directory("/private/var/db",0755,0,0);
    directory("/private/var/db/timezone",0755,0,0);
    directory("/private/var/log",0755,0,0);
    directory("/private/var/root",0755,0,0);
    directory("/private/var/root/Library",0700,0,0);
    directory("/private/var/preferences",0755,0,0);
    directory("/private/var/mobile",0711,501,501);
    directory("/private/var/mobile/Library",0700,501,501);
    directory("/private/var/mobile/tmp",0700,501,501);
    directory("/private/var/mobile/Library/Preferences",0700,501,501);
#endif
    if ((err=syscall6(57,(long)"/usr/share/zoneinfo.default",
                      (long)"/private/var/db/timezone/zoneinfo",0,0,0,0))) stop("zoneinfo",err);
    if ((err=syscall6(57,(long)"/var/db/timezone/zoneinfo/US/Pacific",
                      (long)"/private/var/db/timezone/localtime",0,0,0,0))) stop("localtime",err);
#ifndef CORAL_DATA
    say("CORAL STAGE writable var in RAM\n");
#endif
}

#if defined(CORAL_DSU) && defined(CORAL_FULL_DISK)
#include "pixel_startup.h"
#include "coral_host.h"
static char coral_host[37];

static void check_host(void)
{
    // gethostuuid(2). A zero timeout would wait indefinitely for IOKit.
    const int64_t timeout[2]={0,100000000};
    uint8_t id[16]={0};
    long err=syscall6(142,(long)id,(long)timeout,0,0,0,0);
    say(!err && coral_host_string(id,coral_host) ?
        "CORAL HOST UUID PASS\n" : "CORAL HOST UUID UNAVAILABLE\n");
}
#endif

#if defined(CORAL_RAM_STARTUP) && (!defined(CORAL_DSU) || defined(CORAL_CURRENT_VAR))
// This /var was created for the mounted build. There is no previous OS
// or user data. Only the explicit Mi 9 comparison also seeds a synthetic
// last migration result. The ramfs goes away at the next reset.
static void version_file(const char *path, unsigned owner)
{
    static const unsigned char version[]={
#include "var_version.inc"
    };
#ifdef CORAL_DSU
    fresh_file(path,version,sizeof(version),0600,owner);
#else
    long fd=syscall6(SYS_open,(long)path,0xa01 /* O_CREAT | O_EXCL | O_WRONLY */,0600,0,0,0);
    if (fd<0) stop(path,fd);
    long n=syscall6(SYS_write,fd,(long)version,sizeof(version),0,0,0);
    long err=syscall6(SYS_close,fd,0,0,0,0,0);
    if (n!=sizeof(version)) stop(path,n<0?n:-5);
    if (err) stop(path,err);
    if ((err=syscall6(16,(long)path,owner,owner,0,0,0))) stop(path,err);
#endif
}

#ifdef CORAL_DSU
static void host_version(const char *prefix,unsigned owner)
{
    if (!coral_host[0]) return;
    char path[160];
    size_t n=append(path,0,sizeof(path),prefix);
    n=append(path,n,sizeof(path),"/ByHost/com.apple.migration.");
    n=append(path,n,sizeof(path),coral_host);
    n=append(path,n,sizeof(path),".plist");
    if (n==sizeof(path)-1) stop("host preference path",-22);
    version_file(path,owner);
}
#endif

static void fresh_var_version(void)
{
    // Keep the plain domains. Use the host from XNU on the direct phone
    // path. The old resident profile retains its original empty host.
#define ROOT_PREFS "/private/var/root/Library/Preferences"
#define MOBILE_PREFS "/private/var/mobile/Library/Preferences"
    directory(ROOT_PREFS "/ByHost",0700,0,0);
    directory(MOBILE_PREFS "/ByHost",0700,501,501);
    version_file(ROOT_PREFS "/com.apple.migration.plist",0);
    version_file(MOBILE_PREFS "/com.apple.migration.plist",501);
#ifdef CORAL_DSU
    host_version(ROOT_PREFS,0);
    host_version(MOBILE_PREFS,501);
#else
    version_file(ROOT_PREFS "/ByHost/com.apple.migration..plist",0);
    version_file(ROOT_PREFS "/ByHost/com.apple.migration.plist",0);
    version_file(MOBILE_PREFS "/ByHost/com.apple.migration..plist",501);
    version_file(MOBILE_PREFS "/ByHost/com.apple.migration.plist",501);
#endif
    version_file(MOBILE_PREFS "/com.apple.DataMigration.plist",501);
#undef ROOT_PREFS
#undef MOBILE_PREFS
    say("CORAL STAGE fresh var version ready\n");
#ifdef CORAL_MIGRATION_SEED
    say("CORAL STAGE migration result seeded\n");
#endif
}
#endif

#ifdef CORAL_FULL_DISK
#ifdef CORAL_DISPLAY
#if !defined(CORAL_DSU) || !defined(CORAL_SETUP_DONE) || defined(CORAL_CURRENT_VAR)
#error "Display profile requires fresh Pixel data"
#endif
#ifdef CORAL_LOCK
#ifndef CORAL_DATA
#error "The lock screen profile requires Pixel Data"
#endif
#include "poster_store.h"
#include "screen_cache.h"
#endif
// The private libraries of user/inject.list on the read-only first stage,
// each for one program. Never replace an existing profile.
static void display_profile(void)
{
#include "coral_inject.h"
    static const char key[]="kern.exec_inject";
    // Keep the readback comparison bytewise. A vectorized comparison
    // can embed a second partial profile in the audited stage.
    static const volatile char profile[]=CORAL_INJECT;
    static char value[sizeof(profile)];
    unsigned count=0;
    long err;
    // LIBRARY PROGRAM;LIBRARY PROGRAM. Open each file by its listed name.
    for (size_t at=0;at<sizeof(profile)-1;++count) {
        char path[96];
        size_t n=0;
        while (profile[at] && profile[at]!=' ') {
            if (n==sizeof(path)-1) stop("display library name",-22);
            path[n++]=profile[at++];
        }
        path[n]=0;
        long fd=syscall6(SYS_open,(long)path,0,0,0,0,0);
        if (fd<0) stop(path,fd);
        if ((err=syscall6(SYS_close,fd,0,0,0,0,0))) stop("close display library",err);
        while (profile[at] && profile[at++]!=';') {}
    }
    if (count!=CORAL_INJECT_COUNT) stop("display library count",-22);
    size_t n=sizeof(value);
    err=syscall6(SYS_sysctlbyname,(long)key,sizeof(key)-1,(long)value,(long)&n,0,0);
    if (err || n!=1 || value[0]) stop("display profile in use",err ? err : -16);
    err=syscall6(SYS_sysctlbyname,(long)key,sizeof(key)-1,0,0,(long)profile,sizeof(profile)-1);
    if (err) stop("set display profile",err);
    n=sizeof(value);
    err=syscall6(SYS_sysctlbyname,(long)key,sizeof(key)-1,(long)value,(long)&n,0,0);
    if (err || n!=sizeof(profile)) stop("read display profile",err ? err : -5);
    for (size_t i=0;i<n;++i)
        if (value[i]!=profile[i]) stop("compare display profile",-5);
    say("CORAL DISPLAY PROFILE PASS\n");
}
#endif

#ifdef CORAL_GPU
#if !defined(CORAL_DSU) || !defined(CORAL_RAM_STARTUP)
#error "Metal requires the direct phone startup"
#endif
#include <stdbool.h>
#include "metal_stage.h"
#ifdef CORAL_AUDIO
#include "audio_stage.h"
#endif
#endif

// System and SystemOS are mounted separately. Supply the two trampoline
// libraries in the path used by libobjc and libffi, without editing either.
static void cryptex_links(void)
{
    long err=syscall6(167,(long)"ramfs",(long)"/usr/lib",0x20 /* MNT_UNION */,0,0,0);
    if (err) stop("mount library overlay",err);
    const char *targets[]={
        "/System/Cryptexes/OS/usr/lib/libobjc-trampolines.dylib",
        "/System/Cryptexes/OS/usr/lib/libffi-trampolines.dylib",
    };
    for (unsigned i=0;i<2;i++) {
        const char *dst=targets[i]+length("/System/Cryptexes/OS");
        if ((err=syscall6(57,(long)targets[i],(long)dst,0,0,0,0))) stop(dst,err);
        long fd=syscall6(SYS_open,(long)dst,0,0,0,0,0);
        if (fd<0) stop(dst,fd);
        syscall6(SYS_close,fd,0,0,0,0,0);
    }
    say("CORAL STAGE Cryptex libraries visible\n");
}
#endif

void start(void)
{
    long fd=syscall6(SYS_open,(long)"/dev/console",0x20002,0,0,0,0);
    if (fd>=0) console=(int)fd;
    if (syscall6(SYS_getpid,0,0,0,0,0,0)!=1) stop("not PID 1",-1);
    say("CORAL STAGE PID 1\n");
    readonly_volume("/flash",SOURCE);
#if defined(CORAL_DSU) && defined(CORAL_FULL_DISK)
#ifndef CORAL_REBUILT
    staged_apps(1);
#endif
#endif
    const char *ctl="kern.hakios_switch_root", *change="/flash private/preboot";
    long err=syscall6(SYS_sysctlbyname,(long)ctl,(long)length(ctl),0,0,
                      (long)change,(long)length(change));
    if (err) stop("switch root",err);
    if ((err=syscall6(12,(long)"/",0,0,0,0,0))) stop("chdir",err);
    readonly_volume("/private/preboot/Cryptexes/OS",SOURCE ",c=1");
    readonly_volume("/private/preboot/Cryptexes/App",SOURCE ",c=2");
    writable_var();
#if defined(CORAL_DSU) && defined(CORAL_FULL_DISK)
    check_host();
    pixel_preferences();
#endif
#if defined(CORAL_RAM_STARTUP) && (!defined(CORAL_DSU) || defined(CORAL_CURRENT_VAR))
    fresh_var_version();
#endif
#ifdef CORAL_FULL_DISK
    cryptex_links();
    // Only a fresh /var needs a restore-created user manifest.
#ifdef CORAL_DATA
    if (data_fresh) {
#endif
    // Leave the dictionary empty so usermanagerd can create its own personas.
    directory("/private/var/keybags",0700,0,0);
    static const unsigned char manifest[]={
#include "persona.inc"
    };
    long person=syscall6(SYS_open,(long)"/private/var/keybags/persona.kb",
                         0xa01 /* O_CREAT | O_EXCL | O_WRONLY */,0600,0,0,0);
    if (person<0) stop("create persona manifest",person);
    long written=syscall6(SYS_write,person,(long)manifest,sizeof(manifest),0,0,0);
    if (written!=sizeof(manifest)) stop("write persona manifest",written);
    if ((err=syscall6(SYS_close,person,0,0,0,0,0))) stop("close persona manifest",err);
#ifdef CORAL_DATA
    }
    data_finish();
    data_inventory();
#ifdef CORAL_LOCK
    default_wallpaper();
    poster_store();
    screen_cache();
#endif
#endif
#endif
    const char *cache="/System/Cryptexes/OS/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64e";
    long shared=syscall6(SYS_open,(long)cache,0,0,0,0,0);
    if (shared<0) stop("open cache",shared);
    char magic[16];
    long n=syscall6(SYS_read,shared,(long)magic,sizeof(magic),0,0,0);
    if (n!=16 || magic[0]!='d' || magic[1]!='y' || magic[2]!='l' || magic[3]!='d')
        stop("read cache",n<0?n:-22);
    syscall6(SYS_close,shared,0,0,0,0,0);
    say("CORAL STAGE OS cache readable\n");
    check_volumes();
#ifdef CORAL_FULL_DISK
#ifdef CORAL_DISPLAY
    display_profile();
#endif
#ifdef CORAL_GPU
    metal_settle();
#endif
#ifdef CORAL_AUDIO
    audio_show();
#endif
    char *argv[]={"/sbin/launchd",NULL};
    char *env[]={"PATH=/usr/bin:/bin:/usr/sbin:/sbin",NULL};
    say("CORAL STAGE exec /sbin/launchd\n");
    err=syscall6(59,(long)argv[0],(long)argv,(long)env,0,0,0);
    stop("exec launchd",err);
#endif
}
