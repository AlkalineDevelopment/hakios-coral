// SPDX-License-Identifier: MIT
// iOS's speaker and microphone on this phone: HakiOS's plug-in for the audio server (pinned
// source, built by lab/display.sh), whose lines are to reach the kernel's notes. The first
// stage shows it where the audio server looks for such plug-ins (user/audio_stage.h).
#include "lines.h"
#define HakiosAudio_Create hakios_audio_create
#include "audio_plugin.c"
#undef HakiosAudio_Create
__attribute__((visibility("default"))) void *HakiosAudio_Create(CFAllocatorRef allocator,CFUUIDRef type);
void *HakiosAudio_Create(CFAllocatorRef allocator,CFUUIDRef type)
{
    static pthread_once_t once=PTHREAD_ONCE_INIT;
    (void)motion_wanted;
    (void)pthread_once(&once,lines_to_notes);
    return hakios_audio_create(allocator,type);
}
