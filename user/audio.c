// SPDX-License-Identifier: MIT
// Inserted into audiomxd alone. Its Bluetooth part connects to bluetoothd, which
// is switched off as long as there is no Bluetooth (tools/pixel_startup.py). It
// was refused and connected again at once, some 5000 times a second: together
// with launchd that took more than one core for as long as the phone was on
// (run 153). Without a connection at all it stays quiet. Goes with bluetoothd's return.
#include <string.h>
#include <xpc/xpc.h>
#include "motion_note.h"

// The SDK keeps this one from iOS programs, the library has it.
extern xpc_connection_t mach_service(const char *,dispatch_queue_t,uint64_t) __asm__("_xpc_connection_create_mach_service");
static bool audio_absent(const char *name) { return name && !strcmp(name,"com.apple.BTAudioHALPlugin.xpc"); }

static xpc_connection_t audio_connect(const char *name,dispatch_queue_t queue,uint64_t flags)
{
    return audio_absent(name) ? NULL : mach_service(name,queue,flags);
}
__attribute__((used,section("__DATA,__interpose"))) static const struct { const void *ours,*theirs; } interposed[]={
    {(const void *)audio_connect,(const void *)mach_service},
};

__attribute__((constructor)) static void coral_audio_start(void)
{
    if (motion_wanted()) motion_note("audio: no connection to bluetoothd");
}
