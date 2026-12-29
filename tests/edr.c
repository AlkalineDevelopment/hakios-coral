// SPDX-License-Identifier: MIT
// The backboardd library with local stand-ins for the loader and libEDR.
#include <assert.h>
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "coral_display.h"

static unsigned observed[CORAL_DISPLAY_EVENTS],opened;
static char order[8];
void coral_display_notify(unsigned event)
{
    assert(event<CORAL_DISPLAY_EVENTS);
    ++observed[event];
}
static void service(void) { strcat(order,"S"); }
__attribute__((unused)) static void add_main(uint32_t display) { assert(display==1); strcat(order,"D"); }
static void *test_open(const char *path,int mode)
{
    ++opened;
    assert(mode==RTLD_NOW && !strcmp(path,"/System/Library/PrivateFrameworks/libEDR.framework/libEDR"));
#ifdef NO_LIBRARY
    return NULL;
#else
    return order;
#endif
}
static void *test_symbol(void *handle,const char *name)
{
    assert(handle==order);
    if (!strcmp(name,"EDRServerStartService")) return (void *)service;
    assert(!strcmp(name,"EDRServerAddMainDisplay"));
#ifdef NO_SYMBOL
    return NULL;
#else
    return (void *)add_main;
#endif
}
#define dlopen test_open
#define dlsym test_symbol
#include "../user/edr.c"

int main(void)
{
#ifdef OTHER_PROGRAM
    assert(!opened && !*order && !observed[CORAL_EDR_STARTED] && !observed[CORAL_EDR_REJECTED]);
#elif defined(NO_LIBRARY) || defined(NO_SYMBOL)
    // Half a server would be worse than none.
    assert(opened==1 && !*order && observed[CORAL_EDR_REJECTED]==1 && !observed[CORAL_EDR_STARTED]);
#else
    assert(opened==1 && !strcmp(order,"SD") && observed[CORAL_EDR_STARTED]==1 && !observed[CORAL_EDR_REJECTED]);
#endif
    puts("PASS EDR service start");
    return 0;
}
