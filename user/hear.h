// SPDX-License-Identifier: MIT
// What iOS's own code writes to its log, as notes for phone-usb log. The functions are
// in every iOS (libsystem_trace), only not in the SDK.
#pragma once
#include <stdlib.h>
#include "motion_note.h"

typedef struct os_log_message_s *os_log_message;
typedef void (^os_log_hook)(uint8_t type,os_log_message message);
extern os_log_hook _os_log_set_hook(uint8_t level,os_log_hook hook) __asm("_os_log_set_hook");
extern char *_os_log_copy_message_string(os_log_message message) __asm("_os_log_copy_message_string");
enum { HEAR_ALL=0 /* OS_LOG_TYPE_DEFAULT */, HEAR_ERRORS=0x10 };
static void hear(uint8_t level)
{
    static os_log_hook before;
    before=_os_log_set_hook(level,^(uint8_t type,os_log_message message) {
        char *text=type==HEAR_ALL || type>=HEAR_ERRORS ? _os_log_copy_message_string(message) : NULL;
        if (text && *text) motion_note("%s: %.200s",type>=HEAR_ERRORS ? "error" : "says",text);
        free(text);
        if (before) before(type,message);
    });
}
