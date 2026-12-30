// SPDX-License-Identifier: MIT
// First stage, just before launchd. Show the audio plug-in (user/audio.c) beside Apple's own,
// as metal_stage.h does it with the Metal driver. Without it iOS has no speaker, and all else
// goes on, so nothing here stops the boot.
#pragma once
#define AUDIO_BUNDLE "/HakiosAudio.driver"
#define AUDIO_FOLDER "/System/Library/Audio/Plug-Ins/HAL"
static void audio_show(void)
{
    struct stat64_head st={0};
    const bool good=!syscall6(167,(long)"ramfs",(long)AUDIO_FOLDER,0x20 /* MNT_UNION */,0,0,0) &&
        !syscall6(57,(long)"/private/preboot" AUDIO_BUNDLE,(long)(AUDIO_FOLDER AUDIO_BUNDLE),0,0,0,0) &&
        !syscall6(15,(long)AUDIO_FOLDER,0555,0,0,0,0) &&
        !syscall6(338 /* stat64 */,(long)(AUDIO_FOLDER AUDIO_BUNDLE "/HakiosAudio"),(long)&st,0,0,0,0) &&
        !syscall6(340 /* lstat64 */,(long)(AUDIO_FOLDER "/BuiltinAudioPlugin.driver"),(long)&st,0,0,0,0);
    say(good ? "CORAL AUDIO plug-in shown\n" : "CORAL AUDIO PLUG-IN NOT SHOWN\n");
}
