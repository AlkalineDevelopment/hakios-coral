// SPDX-License-Identifier: MIT
// Both speaker amplifiers for coral_sound.c, as HakiOS's board/audio.h wants a driver for
// them. They are found, set up and read back whenever sound starts. But they are powered
// up only after somebody at the cable has allowed it for this run (phone-usb sound 5):
// until then all goes its way as if they played, and nobody can hear a thing. tests/amps.c.
#pragma once
#include "coral_amps.h"

struct coral_speakers {
    const struct coral_io *io;
    struct coral_amp_unit unit[2];
    bool aloud,broken;
    unsigned starts;
};
static inline bool speaker_told(struct coral_speakers *s,unsigned i,const char *what,enum coral_amp_code e)
{
    if (!e) return true;
    printf("CORAL SPEAKER %s: %s: %s, at %#x\n",coral_amps[i].name,what,coral_amp_words[e],s->unit[i].detail);
    s->broken=true;
    return false;
}
static inline void coral_speakers_cut(struct coral_speakers *s) { for (unsigned i=0;i<2;i++) coral_amp_cut(&s->unit[i]); }
// Out of reset, set up, muted, powered down.
static inline bool coral_speakers_prepare(struct coral_speakers *s,const struct coral_io *io)
{
    s->io=io;
    s->broken=!io;
    for (unsigned i=0;i<2 && !s->broken;i++) (void)speaker_told(s,i,"set up",coral_amp_prepare(&s->unit[i],io,&coral_amps[i],i));
    if (s->broken) { if (io) coral_speakers_cut(s); return false; }
    printf("CORAL SPEAKER both amplifiers are set up, muted and powered down%s\n",s->aloud ? "" : ", and stay so in this run");
    return true;
}
static inline bool coral_speakers_start(struct coral_speakers *s)
{
    if (s->broken) return false;
    s->starts++;
    if (!s->aloud) return true;
    for (unsigned i=0;i<2;i++) if (!speaker_told(s,i,"power up",coral_amp_start(&s->unit[i]))) { coral_speakers_cut(s); return false; }
    return true;
}
static inline bool coral_speakers_healthy(struct coral_speakers *s)
{
    for (unsigned i=0;i<2 && !s->broken;i++) if (s->unit[i].on) (void)speaker_told(s,i,"while it plays",coral_amp_look_after(&s->unit[i]));
    if (s->broken) coral_speakers_cut(s);
    return !s->broken;
}
// Eighths of a dB under Android's level. The chips go there by themselves, 6 dB in 4 ms.
static inline bool coral_speakers_volume(struct coral_speakers *s,uint32_t below)
{
    if (s->broken) return false;
    for (unsigned i=0;i<2;i++)
        if (s->unit[i].on && !coral_amp_volume(&s->unit[i],below)) { (void)speaker_told(s,i,"volume",AMP_NOT_TAKEN); coral_speakers_cut(s); return false; }
    return true;
}
static inline void coral_speakers_rest(struct coral_speakers *s)
{
    for (unsigned i=0;i<2;i++) {
        const bool was=s->unit[i].on;
        coral_amp_rest(&s->unit[i]);
        if (was && !s->unit[i].ready) s->broken=true;       // It did not go down as told, and is in reset now
    }
}
