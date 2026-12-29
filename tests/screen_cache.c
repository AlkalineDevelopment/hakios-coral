// SPDX-License-Identifier: MIT
// PID 1 drops one cache file, and nothing about that file can stop a boot.
#include <assert.h>
#include <stdio.h>
#include <string.h>
static long answer;
static unsigned calls;
static char said[128];
static void say(const char *s) { strncat(said,s,sizeof(said)-strlen(said)-1); }
static void say_error(long e) { (void)e; say("E"); }
static long syscall6(long n,long a,long b,long c,long d,long e,long f)
{
    assert(n==10 && !b && !c && !d && !e && !f && !calls++);
    assert(!strcmp((const char *)a,"/private/var/containers/Shared/SystemGroup/"
        "systemgroup.com.apple.mobilegestaltcache/Library/Caches/com.apple.MobileGestalt.plist"));
    return answer;
}
#include "../user/screen_cache.h"

int main(void)
{
    const struct { long rc; const char *line; } cases[]={
        {0,"CORAL SCREEN CACHE DROPPED\n"},{-2,"CORAL SCREEN CACHE NONE\n"},
        {-1,"CORAL SCREEN CACHE KEPT E\n"},{-30,"CORAL SCREEN CACHE KEPT E\n"}};
    for (unsigned i=0;i<4;i++) {
        answer=cases[i].rc; calls=0; said[0]=0;
        screen_cache();
        assert(calls==1 && !strcmp(said,cases[i].line));
    }
    puts("PASS screen answers dropped on every boot, never fatal");
    return 0;
}
