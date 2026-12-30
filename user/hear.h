// SPDX-License-Identifier: MIT
// What iOS's own code writes to its log, as notes for phone-usb log. The functions are
// in every iOS (libsystem_trace), only not in the SDK.
#pragma once
#include <stdlib.h>
#include <string.h>
#include "motion_note.h"

typedef struct os_log_message_s *os_log_message;
typedef void (^os_log_hook)(uint8_t type,os_log_message message);
extern os_log_hook _os_log_set_hook(uint8_t level,os_log_hook hook) __asm("_os_log_set_hook");
extern char *_os_log_copy_message_string(os_log_message message) __asm("_os_log_copy_message_string");
enum { HEAR_ALL=0 /* OS_LOG_TYPE_DEFAULT */, HEAR_ERRORS=0x10 };
// What is said with every picture would leave no room for the rest. The same words, numbers
// aside, come three times and then every 256th time.
static bool hear_enough(const char *text)
{
    static struct { uint32_t words,times; } heard[64];
    uint32_t words=2166136261u;
    for (unsigned i=0;text[i] && i<120;i++) if (!(text[i]>='0' && text[i]<='9')) words=(words^(uint8_t)text[i])*16777619u;
    const unsigned at=words%64;
    if (__atomic_exchange_n(&heard[at].words,words,__ATOMIC_RELAXED)!=words) __atomic_store_n(&heard[at].times,0,__ATOMIC_RELAXED);
    const uint32_t times=__atomic_add_fetch(&heard[at].times,1,__ATOMIC_RELAXED);
    return times>3 && times%256;
}
// Of what is no error only what became of a photograph or a film
static bool hear_telling(const char *text)
{
    static const char *const words[]={"captureID:","ecording","rror","ailed","annot","library","Unable","unsupported"};
    for (unsigned i=0;i<sizeof(words)/sizeof(words[0]);i++) if (strstr(text,words[i])) return true;
    return false;
}
// "<<<< Class >>>> -[Class method:with:many:parts:]: what it is about": from the method's last
// letters on. A line of the log holds 225.
static const char *hear_short(const char *text)
{
    const char *end=strncmp(text,"<<<<",4) ? NULL : strchr(text,']');
    // Also in a block of the method: "]_block_invoke_2: "
    const char *colon=end ? strstr(end,": ") : NULL;
    if (!colon || colon-end>24 || end-text<60) return text;
    return end-40;
}
static void hear(uint8_t level)
{
    static os_log_hook before;
    before=_os_log_set_hook(level,^(uint8_t type,os_log_message message) {
        char *text=type==HEAR_ALL || type>=HEAR_ERRORS ? _os_log_copy_message_string(message) : NULL;
        if (text && *text && (type>=HEAR_ERRORS || hear_telling(text)) && !hear_enough(text)) motion_note("%s: %.200s",type>=HEAR_ERRORS ? "error" : "says",hear_short(text));
        free(text);
        if (before) before(type,message);
    });
}
