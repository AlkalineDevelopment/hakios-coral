// SPDX-License-Identifier: APSL-2.0
// Checks shared by the libraries inserted into the stock programs. Adapted
// from HakiOS inject_sb.c and inject_poster.c, 2026-12-28, see NOTICE.md.
#pragma once
#include <errno.h>
#include <objc/runtime.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>
#include "coral_display.h"

static Method coral_method(const char *owner,bool of_class,const char *name)
{
    Class cls=objc_getClass(owner);
    SEL sel=sel_registerName(name);
    return !cls ? NULL : of_class ? class_getClassMethod(cls,sel) : class_getInstanceMethod(cls,sel);
}

// The value of a boot argument as the kernel's PE_parse_boot_argn sees it:
// a whole word, and a bare name means one.
static inline bool coral_boot_word(const char *args,const char *name)
{
    size_t n=strlen(name);
    for (const char *p=args;*p;) {
        while (*p==' ') ++p;
        size_t len=strcspn(p," ");
        if (len==n && !strncmp(p,name,n)) return true;
        if (len>n && p[n]=='=' && !strncmp(p,name,n) && strtoul(p+n+1,NULL,0)) return true;
        p+=len;
    }
    return false;
}

// The framebuffer driver offers a Metal plug-in for either argument. Leave
// Apple's own choices alone then, and also if the arguments are unreadable.
static inline bool coral_metal(void)
{
    char args[1025]={0};
    size_t size=sizeof(args)-1;
    return sysctlbyname("kern.bootargs",args,&size,NULL,0) ||
        coral_boot_word(args,"metal") || coral_boot_word(args,"arcturus");
}
