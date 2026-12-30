// SPDX-License-Identifier: APSL-2.0
// The phone's audio DSP: board/adsp.c a second time, beside the first, which is
// the sensor processor's (patches/0068, 0080). Its own numbers are in that file
// under CORAL_AUDIO_DSP. Only builds with CORAL_AUDIO=1 have it. There it starts by
// itself when iOS has found its speaker (user/audio.c), and phone-usb can ask for
// single steps. tests/adsp.c plays the DSP.
#include "coral_ufs_profile.h"
#if CORAL_AUDIO
#include <mach/mach_types.h>
#include <sys/board/audio.h>

static unsigned coral_audio_steps;

#define CORAL_AUDIO_DSP 1
// What the first copy exports under these names stays the sensors'.
#define hakios_adsp_init coral_dsp_begin
#define hakios_adsp_stop coral_dsp_stop
#define hakios_adsp_quiesce coral_dsp_quiesce
#define hakios_adsp_qrtr coral_dsp_qrtr
#define hakios_adsp_fastrpc_open coral_dsp_fastrpc_open
#define hakios_adsp_fastrpc_send coral_dsp_fastrpc_send
#define hakios_adsp_fw_file coral_dsp_fw_file
#define hakios_adsp_fw_free coral_dsp_fw_free
#define hakios_adsp_apr coral_dsp_apr
#define hakios_adsp_apr_events coral_dsp_apr_events
#define hakios_adsp_apr_events_second coral_dsp_apr_events_second
// The sound is coral_sound.c's. The microphones have no such path yet.
#define hakios_sound_dsp_down coral_sound_down
#define hakios_sound_quiesce coral_sound_quiesce
#define hakios_mic_dsp_down() ((void)0)
extern void coral_sound_down(void),coral_sound_quiesce(void);
extern bool coral_sound_run(unsigned what);
#include "adsp.c"
#undef printf

// One request at a time, on a thread, since a start takes seconds. A DSP that
// runs is left alone until step 0 stops it.
enum { AUDIO_SOUND=1<<8 };
static bool coral_audio_busy;

static void coral_audio_work(void *arg,__unused wait_result_t r)
{
    extern unsigned coral_lmh_ready(void);
    unsigned what=(unsigned)(uintptr_t)arg,n=what&255;
    // After the clocks' own calls to the firmware, as the sensors' start waits.
    for (unsigned i=0;i<300 && !coral_lmh_ready();i++) delay_for_interval(200,NSEC_PER_MSEC);
    if (what&AUDIO_SOUND) {
        bool on=(dsp_started && audio_up) || n>4;
        printf("CORAL SOUND %u %s\n",n,!on ? "needs the audio DSP, audio 11 first" : coral_sound_run(n) ? "asked for" : "refused");
    } else if (!n) coral_dsp_stop();
    else if (dsp_started) printf("CORAL AUDIO the DSP is on already\n");
    else {
        coral_audio_steps=n;
        coral_dsp_begin();
        image_forget();                 // Unpacked, 12 MiB. Nothing after the steps needs it
        printf("CORAL AUDIO %u of %u steps, the DSP is %s\n",step,n,dsp_started ? "on" : "off");
    }
    __atomic_store_n(&coral_audio_busy,false,__ATOMIC_RELEASE);
    thread_terminate(current_thread());
}
static bool coral_audio_ask(unsigned what)
{
    thread_t t;
    if (__atomic_exchange_n(&coral_audio_busy,true,__ATOMIC_ACQ_REL)) return false;
    if (kernel_thread_start(coral_audio_work,(void *)(uintptr_t)what,&t)!=KERN_SUCCESS) {
        __atomic_store_n(&coral_audio_busy,false,__ATOMIC_RELEASE);
        return false;
    }
    thread_deallocate(t);
    return true;
}

// From coral_media.h. The steps are those of adsp.c: 1 only reads, 7 starts the
// DSP, 11 has its audio services answer and leaves it on.
bool coral_audio_run(unsigned steps),coral_audio_sound(unsigned level);
bool coral_audio_run(unsigned steps) { return steps<=STEPS && coral_audio_ask(steps); }
bool coral_audio_sound(unsigned level) { return level<=6 && coral_audio_ask(AUDIO_SOUND|level); }

// The audio server says how loud its speaker is to be as soon as it has one. Not before that:
// a start has enough to do, and a phone without the plug-in needs no DSP.
static void coral_audio_by_itself(__unused void *arg,__unused wait_result_t r)
{
    uint32_t below,generation=0;
    bool muted;
    while (!hakios_audio_volume(&below,&muted,&generation) || !generation) delay_for_interval(500,NSEC_PER_MSEC);
    for (unsigned step=0;step<2;step++) {
        while (!coral_audio_ask(step ? AUDIO_SOUND|4 : STEPS)) delay_for_interval(200,NSEC_PER_MSEC);
        while (__atomic_load_n(&coral_audio_busy,__ATOMIC_ACQUIRE)) delay_for_interval(50,NSEC_PER_MSEC);
    }
    thread_terminate(current_thread());
}
void coral_audio_init(void);
void coral_audio_init(void)
{
    thread_t t;
    if (kernel_thread_start(coral_audio_by_itself,NULL,&t)==KERN_SUCCESS) thread_deallocate(t);
}
#endif
