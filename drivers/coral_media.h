// SPDX-License-Identifier: MIT
// What phone-usb may ask of the sound and the cameras: the part in the upper
// byte of the request's value, what to do in the lower one. Shared with
// tools/phone_usb.c. Nothing of these parts runs without being asked.
#pragma once
#include <stdbool.h>
#include <string.h>

enum coral_media_part { MEDIA_AUDIO, MEDIA_SOUND, MEDIA_CAMERA, MEDIA_CHIPS, MEDIA_PORT, MEDIA_VIDEO, MEDIA_LOUD, MEDIA_CACHE };

static inline int coral_media_value(const char *part,int what)
{
    static const struct { const char *name; int part,most; } parts[]={
        {"audio",MEDIA_AUDIO,11},       // Steps of the audio DSP's start. 0 turns it off
        {"sound",MEDIA_SOUND,6},        // coral_sound.c. 4 is what iOS plays, 0 stops it, 6 keeps it silent, 5 no longer
        {"camera",MEDIA_CAMERA,11},     // coral_camera.c. 1 the regulator, 2 to 4 one camera's id, 6 to 8 its picture, 9 to 11 raw
        {"chips",MEDIA_CHIPS,2},        // coral_chips.c. 1 the amplifiers' ids, 2 the microphones' chip
        {"port",MEDIA_PORT,255},        // The same. So many seconds of what is in the USB-C port
        {"loud",MEDIA_LOUD,102},        // The speakers at iOS's loudest: so many dB under Android's level, 6 at least
        {"cache",MEDIA_CACHE,2},        // coral_startup.h. The processors' part of the last cache: 0 off, 1 on, 2 only looks
        {"video",MEDIA_VIDEO,2},        // venus.c. 1 decodes a test picture, 2 leaves it on, 0 turns it off
    };
    for (unsigned i=0;i<sizeof(parts)/sizeof(parts[0]);i++)
        if (!strcmp(part,parts[i].name)) return what<0 || what>parts[i].most ? -1 : parts[i].part<<8|what;
    return -1;
}

#ifdef CORAL_AUDIO
extern bool coral_audio_run(unsigned steps),coral_audio_sound(unsigned level),coral_camera_run(unsigned what),
            coral_chips_run(unsigned what),coral_port_run(unsigned seconds),coral_video_run(unsigned what),coral_sound_loud(unsigned db),
            coral_cache_run(unsigned what);
static inline bool coral_media_run(unsigned value)
{
#if CORAL_AUDIO
    if (value>>8==MEDIA_AUDIO) return coral_audio_run(value&255);
    if (value>>8==MEDIA_SOUND) return coral_audio_sound(value&255);
    if (value>>8==MEDIA_LOUD) return coral_sound_loud(value&255);
#endif
#if CORAL_CAMERA
    if (value>>8==MEDIA_CAMERA) return coral_camera_run(value&255);
#endif
#if CORAL_CHIPS
    if (value>>8==MEDIA_CHIPS) return coral_chips_run(value&255);
    if (value>>8==MEDIA_PORT) return coral_port_run(value&255);
#endif
#if CORAL_VIDEO
    if (value>>8==MEDIA_VIDEO) return coral_video_run(value&255);
#endif
    if (value>>8==MEDIA_CACHE) return coral_cache_run(value&255);
    return false;
}
#endif
