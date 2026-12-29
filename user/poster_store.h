// SPDX-License-Identifier: MIT
// PosterBoard picks a new device's first poster only while it creates its
// store. An earlier boot on this Data volume can have stored Mercury, which
// needs Metal. Rename that store once, before launchd, and never delete it.
#pragma once
#include <stdbool.h>
#define POSTERS "/private/var/mobile/Library/Application Support/PRBPosterExtensionDataStore"

static bool poster_find(const char *path,unsigned type,struct stat64_head *st)
{
    *st=(struct stat64_head){0};
    long err=syscall6(340 /* lstat64 */,(long)path,(long)st,0,0,0,0);
    if (err==-2) return false;
    if (err) stop("poster store",err);
    if ((st->mode&0170000)!=type) stop("poster store type",-20);
    return true;
}

static void poster_store(void)
{
    static const char marker[]="/private/var/.coral-poster",tag[]="coral-poster-v1";
    static const char store[]=POSTERS,aside[]=POSTERS ".before-coral";
    struct stat64_head st;
    if (poster_find(marker,0100000,&st)) {
        // Even an empty marker comes after the rename. Any later store
        // holds what iOS or a person chose since then.
        say("CORAL POSTER STORE KEPT\n");
        return;
    }
    bool old=poster_find(store,0040000,&st),moved=poster_find(aside,0040000,&st);
    if (old && moved) {
        // This cannot be our own interrupted rename. Touch neither copy.
        say("CORAL POSTER STORE AMBIGUOUS\n");
        return;
    }
    long err;
    if (old && (err=syscall6(128 /* rename */,(long)store,(long)aside,0,0,0,0))) stop("rename poster store",err);
    // The marker's sync also commits the rename. After a reset in between,
    // the next boot finds the renamed store and only adds the marker.
    long fd=syscall6(SYS_open,(long)marker,0xa01,0600,0,0,0);
    if (fd<0) stop("poster marker create",fd);
    long n=syscall6(SYS_write,fd,(long)tag,sizeof(tag),0,0,0);
    if (n!=sizeof(tag) || syscall6(95 /* fsync */,fd,0,0,0,0,0) ||
        syscall6(SYS_close,fd,0,0,0,0,0)) stop("poster marker sync",-5);
    say(old ? "CORAL POSTER STORE ASIDE\n" : "CORAL POSTER STORE NEW\n");
}
