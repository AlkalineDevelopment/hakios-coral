// SPDX-License-Identifier: APSL-2.0
// Inserted into bluetoothd alone. Before it speaks to the controller it has
// BlueTool load the firmware, and waits for the answer. The kernel has done that
// already (drivers/radio/bt_uart.c), BlueTool finds nothing of Apple's to load and
// bluetoothd waited for good (run 176). So this answers "done", but only if the
// kernel says that the firmware is in. Everything else goes to BlueTool.
// The questions and the answer are iPadOS-nabu's finding (bt_address.c).
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <string.h>
#include <xpc/xpc.h>
#include "motion_note.h"

#define BT_SERVICE "com.apple.BlueTool"

static bool bt_loaded(void)
{
    io_service_t s=IOServiceGetMatchingService(MACH_PORT_NULL,IOServiceNameMatching("bluetooth"));
    if (!s) return false;
    CFTypeRef yes=IORegistryEntryCreateCFProperty(s,CFSTR("hakios-bt-firmware-loaded"),kCFAllocatorDefault,0);
    bool loaded=yes==kCFBooleanTrue;
    if (yes) CFRelease(yes);
    IOObjectRelease(s);
    return loaded;
}

// The answer to a script of the firmware's, or NULL: not one of them. Follows the Create rule.
static xpc_object_t bt_answer(const char *service,xpc_object_t request,bool (*loaded)(void))
{
    if (!service || strcmp(service,BT_SERVICE) || !request || xpc_get_type(request)!=XPC_TYPE_DICTIONARY) return NULL;
    const char *method=xpc_dictionary_get_string(request,"kMsgId");
    xpc_object_t args=xpc_dictionary_get_value(request,"kMsgArgs");
    if (!method || strcmp(method,"RunBuiltinScript") || !args || xpc_get_type(args)!=XPC_TYPE_DICTIONARY) return NULL;
    const char *script=xpc_dictionary_get_string(args,"script");
    if (!script || (strcmp(script,"boot") && strcmp(script,"init") && strcmp(script,"deepsleep")) || !loaded()) return NULL;
    xpc_object_t reply=xpc_dictionary_create(NULL,NULL,0);
    if (!reply) return NULL;
    xpc_dictionary_set_int64(reply,"result",0);
    xpc_dictionary_set_int64(reply,"manufacturer",29);      // Qualcomm's number
    xpc_dictionary_set_string(reply,"firmware","Qualcomm WCN3990");
    return reply;
}

#ifndef CORAL_BLUETOOTH_TEST
static xpc_object_t bt_ask(xpc_connection_t c,xpc_object_t request)
{
    static _Atomic unsigned said;
    const char *service=xpc_connection_get_name(c);
    xpc_object_t reply=bt_answer(service,request,bt_loaded);
    if (service && !strcmp(service,BT_SERVICE) && motion_wanted() && said++<24) {
        const bool d=request && xpc_get_type(request)==XPC_TYPE_DICTIONARY;
        const char *method=d ? xpc_dictionary_get_string(request,"kMsgId") : NULL;
        xpc_object_t args=d ? xpc_dictionary_get_value(request,"kMsgArgs") : NULL;
        const char *script=args && xpc_get_type(args)==XPC_TYPE_DICTIONARY ? xpc_dictionary_get_string(args,"script") : NULL;
        motion_note("bluetoothd asks BlueTool: %.40s %.40s: %s",method ? method : "?",script ? script : "",
                    reply ? "answered here" : "passed on");
    }
    return reply ? reply : xpc_connection_send_message_with_reply_sync(c,request);
}
__attribute__((used,section("__DATA,__interpose"))) static const struct { const void *ours,*theirs; } bt_interposed[]={
    {(const void *)bt_ask,(const void *)xpc_connection_send_message_with_reply_sync},
};

__attribute__((constructor)) static void coral_bluetooth_start(void)
{
    if (motion_wanted()) motion_note("bluetoothd: the controller %s its firmware",bt_loaded() ? "has" : "does not have");
}
#endif
