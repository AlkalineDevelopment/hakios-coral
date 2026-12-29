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
#include "metal.h"

static Method coral_method(const char *owner,bool of_class,const char *name)
{
    Class cls=objc_getClass(owner);
    SEL sel=sel_registerName(name);
    return !cls ? NULL : of_class ? class_getClassMethod(cls,sel) : class_getInstanceMethod(cls,sel);
}
