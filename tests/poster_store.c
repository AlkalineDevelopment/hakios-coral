// SPDX-License-Identifier: MIT
// PID 1's one-time rename of an earlier poster store, on a scratch directory.
// An interruption is placed after each system call. Nothing may be lost.
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SYS_read 3
#define SYS_write 4
#define SYS_open 5
#define SYS_close 6
struct stat64_head { uint16_t mode; int64_t size; };
static char root[256],said[64];
static jmp_buf out;
static int budget=1000;
static bool synced;

static void say(const char *s) { snprintf(said,sizeof(said),"%s",s); }
static __attribute__((noreturn)) void stop(const char *what,long error)
{
    (void)error;
    snprintf(said,sizeof(said),"STOP %s",what);
    longjmp(out,1);
}
static const char *full(char *to,long path)
{
    snprintf(to,512,"%s%s",root,(const char *)path);
    return to;
}
static long syscall6(long number,long a,long b,long c,long d,long e,long f)
{
    char x[512],y[512];
    long rc=-1;
    (void)c; (void)d; (void)e; (void)f;
    if (!budget--) longjmp(out,2);
    if (number==340) {
        struct stat st;
        rc=lstat(full(x,a),&st);
        if (!rc) *(struct stat64_head *)b=(struct stat64_head){(uint16_t)st.st_mode,st.st_size};
    } else if (number==128) {
        // Never over an existing name, not even an empty directory.
        assert(access(full(y,b),F_OK));
        rc=rename(full(x,a),y);
    } else if (number==SYS_open) {
        assert(b==0xa01 && c==0600);
        rc=open(full(x,a),O_CREAT|O_EXCL|O_WRONLY,0600);
    } else if (number==SYS_write) rc=write((int)a,(const void *)b,(size_t)c);
    else if (number==95) { rc=fsync((int)a); synced=true; }
    else if (number==SYS_close) { assert(synced); rc=close((int)a); }
    else abort();
    return rc<0 ? -errno : rc;
}
#include "../user/poster_store.h"

#define FOLDER "/private/var/mobile/Library/Application Support"
static void make(const char *name)
{
    char cmd[1024];
    snprintf(cmd,sizeof(cmd),"mkdir -p '%s%s' && echo mine > '%s%s/data'",root,name,root,name);
    assert(!system(cmd));
}
static bool there(const char *name)
{
    char path[512];
    snprintf(path,sizeof(path),"%s%s",root,name);
    return !access(path,F_OK);
}
static void begin(const char *base,unsigned n)
{
    char cmd[600];
    snprintf(root,sizeof(root),"%s/%u",base,n);
    snprintf(cmd,sizeof(cmd),"mkdir -p '%s%s'",root,FOLDER);
    assert(!system(cmd));
}
static int run(int calls)
{
    budget=calls;
    synced=false;
    said[0]=0;
    int rc=setjmp(out);
    if (!rc) poster_store();
    return rc;
}
#define MARK "/private/var/.coral-poster"
#define ASIDE POSTERS ".before-coral"

int main(int argc,char **argv)
{
    assert(argc==2);
    unsigned n=0;
    begin(argv[1],n++);                     // new Data
    assert(!run(1000) && !strcmp(said,"CORAL POSTER STORE NEW\n") && there(MARK) && !there(ASIDE));
    make(POSTERS);                          // PosterBoard's own store afterwards
    assert(!run(1000) && !strcmp(said,"CORAL POSTER STORE KEPT\n") && there(POSTERS "/data") && !there(ASIDE));

    begin(argv[1],n++);                     // reused Data with a stored poster
    make(POSTERS);
    assert(!run(1000) && !strcmp(said,"CORAL POSTER STORE ASIDE\n"));
    assert(!there(POSTERS) && there(ASIDE "/data") && there(MARK));
    make(POSTERS);
    for (unsigned i=0;i<3;i++) assert(!run(1000) && !strcmp(said,"CORAL POSTER STORE KEPT\n"));
    assert(there(POSTERS "/data") && there(ASIDE "/data"));

    begin(argv[1],n++);                     // two stores and no marker
    make(POSTERS);
    make(ASIDE);
    assert(!run(1000) && !strcmp(said,"CORAL POSTER STORE AMBIGUOUS\n"));
    assert(there(POSTERS "/data") && there(ASIDE "/data") && !there(MARK));

    // A reset after any call, with an unsynced marker lost or kept. The next
    // boot has to finish with the same single copy.
    for (int k=0;k<18;k++) {
        int calls=k/2;
        begin(argv[1],n++);
        make(POSTERS);
        int rc=run(calls);
        assert(rc==2 || (calls==8 && !rc));
        assert(there(POSTERS "/data")!=there(ASIDE "/data"));
        if (rc==2 && there(MARK) && !synced && k%2) {
            char path[512];
            unlink(full(path,(long)MARK));
        }
        assert(!run(1000) && there(MARK) && there(ASIDE "/data") && !there(POSTERS));
    }

    begin(argv[1],n++);                     // unexpected types
    char path[512];
    full(path,(long)POSTERS);
    int fd=open(path,O_CREAT|O_WRONLY,0600);
    assert(fd>=0 && !close(fd));
    assert(run(1000)==1 && !strcmp(said,"STOP poster store type") && there(POSTERS) && !there(MARK));
    begin(argv[1],n++);
    make(MARK);
    assert(run(1000)==1 && !strcmp(said,"STOP poster store type"));
    puts("PASS poster store renamed once, across resets and unknown states");
    return 0;
}
