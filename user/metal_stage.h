// SPDX-License-Identifier: MIT
// First stage, just before launchd. Show the Metal plug-in where Metal looks
// for it, then settle once who draws in this boot. CORAL_METAL_FALLBACK=1
// builds a phone that goes on in software when Metal is broken. Without it
// the boot stops and names what failed.
#pragma once
#define METAL_BUNDLE "/HakiosMetal.bundle"
#define METAL_FOLDER "/System/Library/Extensions"
#define METAL_CACHE  "/private/var/db/hakios-metal-cache"
#define METAL_TRIAL  METAL_CACHE "/trial"
#define METAL_STATE  "kern.hakios.coral_metal"
#define METAL_ICONS  METAL_CACHE "/icons"
#define ICON_STORE   "/private/var/containers/Shared/SystemGroup/systemgroup.com.apple.lsd.iconscache/Library/Caches/com.apple.IconsCache"

// Metal calls stat() on this name and wants a directory, so a link will do.
// The union leaves the stock directory below it readable.
static bool metal_show(void)
{
    if (syscall6(167,(long)"ramfs",(long)METAL_FOLDER,0x20 /* MNT_UNION */,0,0,0) ||
        syscall6(57,(long)"/private/preboot" METAL_BUNDLE,(long)(METAL_FOLDER METAL_BUNDLE),0,0,0,0) ||
        syscall6(15,(long)METAL_FOLDER,0555,0,0,0,0)) return false;
    // Through the same path that dyld will take
    static const volatile unsigned char arm64e[]={0xcf,0xfa,0xed,0xfe,0x0c,0,0,1,2,0,0,0x80,8,0,0,0};
    unsigned char found[sizeof(arm64e)];
    long fd=syscall6(SYS_open,(long)(METAL_FOLDER METAL_BUNDLE "/HakiosMetal"),0,0,0,0,0);
    if (fd<0) return false;
    bool good=syscall6(SYS_read,fd,(long)found,sizeof(found),0,0,0)==sizeof(found);
    for (unsigned i=0;i<sizeof(found);i++) good=good && found[i]==arm64e[i];
    struct stat64_head st={0};
    return !syscall6(SYS_close,fd,0,0,0,0,0) && good &&
        !syscall6(340 /* lstat64 */,(long)(METAL_FOLDER "/AGXMetalA13.bundle"),(long)&st,0,0,0,0);
}

// Compiled shaders stay on Data. Each user makes a private folder inside, and
// the plug-in checks owner, mode, compiler and sum of every file it takes.
static bool metal_cache(void)
{
    struct stat64_head st={0};
    long err=syscall6(136,(long)METAL_CACHE,01777,0,0,0,0);
    if (err && err!=-17) return false;
    if (syscall6(340,(long)METAL_CACHE,(long)&st,0,0,0,0) || (st.mode&0170000)!=0040000) return false;
    return !syscall6(16,(long)METAL_CACHE,0,0,0,0,0) && !syscall6(15,(long)METAL_CACHE,01777,0,0,0,0);
}

// iOS keeps every icon that it has drawn. Those of the first starts, when the icon
// service had no Metal device, are empty for half of Settings, and it goes on showing
// them. Put that store aside once, so that all are drawn again. It is only a cache.
static void metal_icons(void)
{
    struct stat64_head st={0};
    if (syscall6(340 /* lstat64 */,(long)METAL_ICONS,(long)&st,0,0,0,0)!=-2) return;
    long err=syscall6(128 /* rename */,(long)ICON_STORE,(long)(ICON_STORE ".software"),0,0,0,0);
    if (err && err!=-2) { say("CORAL ICONS LEFT AS THEY ARE\n"); return; }
    long fd=syscall6(SYS_open,(long)METAL_ICONS,0xb01 /* O_CREAT | O_EXCL | O_NOFOLLOW | O_WRONLY */,0600,0,0,0);
    if (fd>=0) syscall6(SYS_close,fd,0,0,0,0,0);
    say(err ? "CORAL ICONS NOT DRAWN YET\n" : "CORAL ICONS TO BE DRAWN AGAIN\n");
}

#ifdef CORAL_METAL_FALLBACK
// backboardd removes this file once the GPU has finished its first frames.
// If it is still here, the last Metal boot never got that far.
static bool metal_trial_left(void)
{
    struct stat64_head st={0};
    return syscall6(340,(long)METAL_TRIAL,(long)&st,0,0,0,0)!=-2;
}

static bool metal_trial_begin(void)
{
    long fd=syscall6(SYS_open,(long)METAL_TRIAL,0xb01 /* O_CREAT | O_EXCL | O_NOFOLLOW | O_WRONLY */,0600,0,0,0);
    if (fd<0) return false;
    bool good=!syscall6(123 /* fchown */,fd,501,501,0,0,0) &&
        syscall6(SYS_write,fd,(long)"1\n",2,0,0,0)==2 && !syscall6(95 /* fsync */,fd,0,0,0,0,0);
    return !syscall6(SYS_close,fd,0,0,0,0,0) && good;
}
#endif

// 1: the kernel tested the GPU and names our plug-in. The GPU driver has
// finished before the first process starts, so there is nothing to wait for.
static int metal_named(void)
{
    int value=0;
    size_t room=sizeof(value);
    long err=syscall6(SYS_sysctlbyname,(long)METAL_STATE,sizeof(METAL_STATE)-1,(long)&value,(long)&room,0,0);
    return !err && room==sizeof(value) && value==1;
}

#ifdef CORAL_METAL_FALLBACK
// Without the names every program finds no Metal device, and the kernel
// starts backboardd with the software renderer's setting.
static long metal_withdraw(void)
{
    int value=0;
    long err=syscall6(SYS_sysctlbyname,(long)METAL_STATE,sizeof(METAL_STATE)-1,0,0,(long)&value,sizeof(value));
    return err ? err : metal_named() ? -16 : 0;
}
#endif

#ifndef CORAL_METAL_FALLBACK
static void metal_settle(void)
{
    if (!metal_named()) stop("Metal GPU driver",-19);
    if (!metal_show()) stop("Metal bundle",-5);
    if (!metal_cache()) stop("Metal shader cache",-5);
    // A trial file of a build that still had the fallback means nothing here.
    syscall6(10 /* unlink */,(long)METAL_TRIAL,0,0,0,0,0);
    metal_icons();
    say("CORAL METAL ON\n");
    say("CORAL METAL REQUIRED\n");
}
#else
static void metal_settle(void)
{
    if (!metal_named()) {
        say("CORAL METAL NOT NAMED\n");
        return;
    }
    const char *problem=NULL;
    if (!metal_show()) problem="CORAL METAL BUNDLE UNREADABLE\n";
    else if (!metal_cache()) problem="CORAL METAL CACHE UNAVAILABLE\n";
    else if (metal_trial_left()) {
        // Draw in software once. The boot after that may try again.
        problem="CORAL METAL HELD BACK\n";
        syscall6(10 /* unlink */,(long)METAL_TRIAL,0,0,0,0,0);
    } else if (!metal_trial_begin()) problem="CORAL METAL TRIAL UNAVAILABLE\n";
    if (!problem) metal_icons();
    say(problem ? problem : "CORAL METAL ON\n");
    long err=problem ? metal_withdraw() : 0;
    // A named plug-in without a bundle has no device either. Only the
    // settings for the software renderer are then missing.
    if (err) { say("CORAL METAL STILL NAMED "); say_error(err); say("\n"); }
}
#endif
