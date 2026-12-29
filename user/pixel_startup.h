// SPDX-License-Identifier: MIT
// Local to the direct UFS first stage. Never replace preferences on reuse.
#pragma once
#include "pixel_startup.inc"
#define LAUNCHD_DB "/private/var/db/com.apple.xpc.launchd"
#ifdef CORAL_WD_TRIAL
#if !defined(CORAL_DATA) || !defined(CORAL_POWERLOG_OFF) || !defined(CORAL_ACTIVE_CLOCKS)
#error "Temporary watchdog comparison requires Pixel Data, PowerLog and clock controls"
#endif
#endif

#define APP_COUNT (sizeof(pixel_apps)/sizeof(pixel_apps[0]))
_Static_assert(APP_COUNT==50 && APP_COUNT<=64,"staged apps must fit the APFS alias table");

// Make an extra in-memory directory name on the same read-only APFS
// volume, before covering /private/var. HakiOS init uses this interface.
static void staged_apps(int install)
{
    for (unsigned i=0;i<APP_COUNT;i++) {
        char path[320];
        const char *name=pixel_apps[i];
        size_t n=append(path,0,sizeof(path),install ? "/flash/Applications/" : "/Applications/");
        n=append(path,n,sizeof(path),name);
        if (install) {
            n=append(path,n,sizeof(path),"=/flash/private/var/staged_system_apps/");
            n=append(path,n,sizeof(path),name);
            const char *ctl="kern.apfs_synthetic";
            long rc=syscall6(SYS_sysctlbyname,(long)ctl,(long)length(ctl),0,0,(long)path,n);
            if (rc) stop("app alias",rc);
        } else {
            append(path,n,sizeof(path),"/Info.plist");
            long fd=syscall6(SYS_open,(long)path,0,0,0,0,0);
            if (fd<0) stop("app manifest",fd);
            char byte;
            long got=syscall6(SYS_read,fd,(long)&byte,1,0,0,0);
            if (got!=1) stop("read app manifest",got<0 ? got : -5);
            if (syscall6(SYS_close,fd,0,0,0,0,0)) stop("close app manifest",-5);
        }
    }
}

// Create exclusively and read the entire file back. Do not overwrite
// any preferences inherited from a data template.
static void fresh_file(const char *path,const unsigned char *data,unsigned size,
                       unsigned mode,unsigned uid)
{
    long fd=syscall6(SYS_open,(long)path,0xa01,0600,0,0,0);
    if (fd<0) stop(path,fd);
#ifdef CORAL_WD_TRIAL
    if (data==pixel_powerlog && !trial_ramfs(LAUNCHD_DB,fd)) stop("override fd",-5);
#endif
    long n=syscall6(SYS_write,fd,(long)data,size,0,0,0);
    if (n!=size || syscall6(SYS_close,fd,0,0,0,0,0)) stop("write RAM file",n<0 ? n : -5);
    long err=syscall6(16,(long)path,uid,uid,0,0,0);
    if (err || (err=syscall6(15,(long)path,mode,0,0,0,0))) stop(path,err);
    fd=syscall6(SYS_open,(long)path,0,0,0,0,0);
    if (fd<0) stop(path,fd);
    unsigned char buf[512];
    for (unsigned at=0;at<size;) {
        unsigned take=size-at<sizeof(buf) ? size-at : sizeof(buf);
        n=syscall6(SYS_read,fd,(long)buf,take,0,0,0);
        if (n!=take) stop("read RAM file",n<0 ? n : -5);
        for (unsigned j=0;j<take;++j) if (buf[j]!=data[at+j]) stop("verify RAM file",-5);
        at+=take;
    }
    if (syscall6(SYS_read,fd,(long)buf,1,0,0,0) || syscall6(SYS_close,fd,0,0,0,0,0))
        stop("check RAM file size",-5);
}

#ifdef CORAL_LOCK
// The stock default wallpaper is HEIC for one screen class. Cover its name
// alone with a RAM copy that selects Stripe. The other files stay visible
// below the union, and the System volume is unchanged.
static void default_wallpaper(void)
{
#define WALLPAPER "/Library/Wallpaper"
    long err=syscall6(167,(long)"ramfs",(long)WALLPAPER,0x20 /* MNT_UNION */,0,0,0);
    if (err) stop("wallpaper mount",err);
    fresh_file(WALLPAPER "/DefaultWallpapers~iphone.plist",pixel_wallpaper,sizeof(pixel_wallpaper),0444,0);
    if ((err=syscall6(15,(long)WALLPAPER,0555,0,0,0,0))) stop("wallpaper permissions",err);
    say("CORAL WALLPAPER DEFAULT PASS\n");
#undef WALLPAPER
}
#endif

static void pixel_preferences(void)
{
    staged_apps(0);
    say("CORAL APP ALIASES 50 PASS\n");
#define THERMAL "/System/Library/ThermalMonitor"
    long err=syscall6(167,(long)"ramfs",(long)THERMAL,0,0,0,0);
    if (err) stop("thermal mount",err);
    fresh_file(THERMAL "/N104AP-Info.plist",pixel_thermal,sizeof(pixel_thermal),0444,0);
    if ((err=syscall6(15,(long)THERMAL,0555,0,0,0,0))) stop("thermal permissions",err);
#undef THERMAL
#ifdef CORAL_WD_TRIAL
    // Preserve lower lookups (including config) on the existing Data
    // volume. A new file created on this RAM mount goes away on reboot.
    if (data_fresh) stop("watchdog trial needs existing Data",-22);
    err=syscall6(167,(long)"ramfs",(long)LAUNCHD_DB,0x20 /* MNT_UNION */,0,0,0);
    if (err || !trial_ramfs(LAUNCHD_DB,-1)) stop("launchd RAM mount",err ? err : -5);
    fresh_file(LAUNCHD_DB "/disabled.plist",pixel_powerlog,sizeof(pixel_powerlog),0644,0);
    if (!trial_ramfs(LAUNCHD_DB,-1)) stop("launchd mount lost",-5);
    say("CORAL WD OVERLAY PASS\n");
#endif
#ifdef CORAL_DATA
    if (!data_fresh) return;
#endif
#if defined(CORAL_SETUP_DONE) && !defined(CORAL_WD_TRIAL)
    fresh_file("/private/var/mobile/Library/Preferences/com.apple.purplebuddy.plist",
               pixel_setup,sizeof(pixel_setup),0600,501);
    say("CORAL SETUP PREFERENCES PASS\n");
#endif
#if defined(CORAL_POWERLOG_OFF) && !defined(CORAL_WD_TRIAL)
#if !defined(CORAL_DISPLAY) || !defined(CORAL_SETUP_DONE) || defined(CORAL_CURRENT_VAR) || defined(CORAL_MIGRATION_SEED)
#error "PowerLog comparison requires fresh display trace"
#endif
    // The restore already supplies this parent on the fresh RAM mount.
    // Confirm creation only. launchd decides whether to apply the override.
    fresh_file(LAUNCHD_DB "/disabled.plist",
               pixel_powerlog,sizeof(pixel_powerlog),0644,0);
    say("CORAL POWERLOG PREFERENCES PASS\n");
#endif
}
