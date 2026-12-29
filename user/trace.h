// SPDX-License-Identifier: MIT
// Diagnostics, only with sensors_log=1 in the boot arguments: the lines that
// Apple's motion code writes to the unified log, which nobody can read on this
// phone, go to the kernel's log. The process then has no other unified log.
// All of it in backboardd. locationd crashed with that, so there and in the apps
// only the code in the named places is heard, and objects are not described.
#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stdio.h>
#include "motion_note.h"
#include "words.h"

// One argument of _os_log_impl's buffer: the kind in the upper half of its first
// byte, then its size, then the value.
struct trace_place { uint64_t from,to; }; // before the slide
static const struct trace_place *trace_places;
static unsigned trace_count;
static uintptr_t trace_slide;

static bool trace_near(uintptr_t caller)
{
    for (unsigned i=0;i<trace_count;i++)
        if (caller>=trace_places[i].from+trace_slide && caller<trace_places[i].to+trace_slide) return true;
    return false;
}

enum { TRACE_NUMBER, TRACE_COUNT, TRACE_TEXT, TRACE_DATA, TRACE_OBJECT };

static size_t trace_value(char *out,size_t room,char how,unsigned kind,const uint8_t *data,unsigned bytes)
{
    int64_t n=0;
    double d=0;
    float f;
    const void *p=NULL;
    char text[100]="?";
    if (bytes<=8) memcpy(&n,data,bytes);
    if (kind==TRACE_TEXT || kind==TRACE_OBJECT) memcpy(&p,data,sizeof(p));
    if (kind==TRACE_TEXT) return (size_t)snprintf(out,room,"%.90s",p ? (const char *)p : "null");
    if (kind==TRACE_OBJECT) {
        CFStringRef s=p ? CFGetTypeID(p)==CFStringGetTypeID() ? CFRetain(p) :
            trace_places ? CFSTR("(object)") : CFCopyDescription(p) : NULL;
        if (s && !CFStringGetCString(s,text,sizeof(text),kCFStringEncodingUTF8)) strcpy(text,"(long)");
        if (s) CFRelease(s);
        return (size_t)snprintf(out,room,"%s",p ? text : "null");
    }
    if (kind!=TRACE_NUMBER) return (size_t)snprintf(out,room,"(%u bytes)",bytes);
    if (strchr("fFeEgGaA",how)) {
        if (bytes==4) { memcpy(&f,data,4); d=f; } else memcpy(&d,data,8);
        return (size_t)snprintf(out,room,"%g",d);
    }
    if (bytes==4 && (how=='d' || how=='i')) n=(int32_t)n;
    return (size_t)snprintf(out,room,strchr("xXp",how) ? "%#llx" : "%lld",(long long)n);
}

static void trace_line(char *out,size_t room,const char *format,const uint8_t *data,uint32_t size)
{
    size_t at=0;
    const uint8_t *end=data+size;
    data+=2;
    for (const char *f=format;*f && at+1<room;f++) {
        if (*f!='%') { out[at++]=*f; continue; }
        if (*++f=='%') { out[at++]='%'; continue; }
        if (*f=='{') { while (*f && *f!='}') f++; if (*f) f++; }
        while (*f && strchr("0123456789.-+ #*hlqzjtL",*f)) f++;
        if (!*f) break;
        while (data+2<=end && data[0]>>4==TRACE_COUNT) data+=2+data[1]; // a precision
        if (data+2>end || data+2+data[1]>end) break;
        at+=trace_value(out+at,room-at,*f,data[0]>>4,data+2,data[1]);
        if (at>=room) at=room-1;
        data+=2+data[1];
    }
    out[at]=0;
}

// Few words are enough to follow a sample's way. Each message only a few times.
static bool trace_wanted(const char *format)
{
    static const char *const topics[]={"rientation","HidInterface","ompass","agnetomet","eading","CLSPU","edometer","otionCoprocessor",
        "HIDDriver","hid driver","hid device","CLGyro","Gyro","ccelerometer","DeviceMotion","SensorFusion","Unsupported HW","sensor"};
    static struct { const char *format; unsigned times; } seen[512];
    static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
    bool topic=false;
    for (unsigned i=0;!topic && i<sizeof(topics)/sizeof(*topics);i++) topic=strstr(format,topics[i])!=NULL;
    if (!topic && !trace_places) return false;
    unsigned at=(unsigned)((uintptr_t)format/4%512),times=0;
    pthread_mutex_lock(&lock);
    for (unsigned i=0;i<512;i++,at=(at+1)%512) {
        if (seen[at].format && seen[at].format!=format) continue;
        seen[at].format=format;
        times=++seen[at].times;
        break;
    }
    pthread_mutex_unlock(&lock);
    return times && (times<=12 || (trace_places && times%200==0));
}

#define TRACE_CALLER() ((uintptr_t)ptrauth_strip(__builtin_return_address(0),ptrauth_key_return_address))
static void trace_log(void *image,void *log,uint8_t type,const char *format,uint8_t *data,uint32_t size)
{
    (void)image; (void)log; (void)type;
    char line[220];
    if (trace_places && !trace_near(TRACE_CALLER())) return;
    if (!format || !data || size<2 || !trace_wanted(format)) return;
    trace_line(line,sizeof(line),format,data,size);
    motion_note("%s",line);
}
static bool trace_on(void *log,uint8_t type) { (void)log; (void)type; return !trace_places || trace_near(TRACE_CALLER()); }

static bool trace_jump(void *from,void *to)
{
    // ldr x16,#8; br x16; the address
    // Both come signed and are used as plain addresses here.
    uintptr_t at=(uintptr_t)ptrauth_strip(from,ptrauth_key_function_pointer);
    uint64_t go=(uint64_t)ptrauth_strip(to,ptrauth_key_function_pointer);
    struct coral_words w={at,4,{0},{0x58000050,0xd61f0200,(uint32_t)go,(uint32_t)(go>>32)}};
    memcpy(w.was,(const void *)at,16);
    return coral_words_put(&w,0)==CORAL_WORDS_PUT;
}

static void trace_start(void)
{
    char args[1024]="";
    size_t size=sizeof(args)-1;
    if (sysctlbyname("kern.bootargs",args,&size,NULL,0) || !strstr(args," sensors_log=1")) return;
    void *line=dlsym(RTLD_DEFAULT,"_os_log_impl"),*on=dlsym(RTLD_DEFAULT,"os_log_type_enabled");
    bool ready=line && on && trace_jump(line,(void *)trace_log) && trace_jump(on,(void *)trace_on);
    motion_note("log lines: %s",ready ? "on" : "off");
}
