// SPDX-License-Identifier: MIT
// One line of a library's to the kernel's log. See patches/0069.
#pragma once
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>

__attribute__((format(printf,1,2))) static void motion_note(const char *format,...)
{
    char line[240];
    va_list list;
    va_start(list,format);
    vsnprintf(line,sizeof(line),format,list);
    va_end(list);
    (void)sysctlbyname("kern.hakios.sensors_note",NULL,NULL,line,strlen(line));
}

static bool motion_wanted(void)
{
    char args[1024]="";
    size_t size=sizeof(args)-1;
    return !sysctlbyname("kern.bootargs",args,&size,NULL,0) && strstr(args," sensors=1");
}
