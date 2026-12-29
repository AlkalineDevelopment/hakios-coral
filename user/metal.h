// SPDX-License-Identifier: MIT
// For the libraries inserted into the stock programs. Settings that make up
// for a missing Metal device apply only while this says there is none.
#pragma once
#include <stdbool.h>
#include <string.h>
#include <sys/sysctl.h>

// The kernel tested its GPU driver in this boot and still names the plug-in.
// An older kernel does not know the name and has no Metal.
static inline bool coral_metal_on(void)
{
    int value=0;
    size_t size=sizeof(value);
    return !sysctlbyname("kern.hakios.coral_metal",&value,&size,NULL,0) && size==sizeof(value) && value==1;
}

// A name in the comma-separated value of a whole boot argument
static inline bool coral_boot_list(const char *args,const char *key,const char *name)
{
    size_t k=strlen(key),n=strlen(name);
    for (const char *p=args;*(p+=strspn(p," "));p+=strcspn(p," ")) {
        if (strncmp(p,key,k) || p[k]!='=') continue;
        for (const char *v=p+k;*v=='=' || *v==',';v+=strcspn(v,", ")) {
            size_t length=strcspn(++v,", ");
            if (length==n && !strncmp(v,name,n)) return true;
        }
        return false;
    }
    return false;
}

// Whether the plug-in gives this program a device: always the window server,
// and the programs that the loader lists for this image.
static inline bool coral_metal_for(const char *program)
{
    char args[1025]={0};
    size_t size=sizeof(args)-1;
    if (!coral_metal_on()) return false;
    if (!strcmp(program,"backboardd")) return true;
    return !sysctlbyname("kern.bootargs",args,&size,NULL,0) && coral_boot_list(args,"metal_procs",program);
}
