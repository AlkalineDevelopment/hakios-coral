// SPDX-License-Identifier: APSL-2.0
// What iOS plays, as far as the pins of the speakers' amplifiers: HakiOS's
// board/sound.c with this phone's numbers. Android's name for the port is
// TERT_TDM_RX_0. The numbers are the factory device tree's (qcom,msm-dai-tdm-
// tert-rx, tert_tdm*) and the vendor partition's mixer paths.
//
// The amplifiers are not here. Nothing in this file has a way to them: they stay
// as the start of the phone left them, and what is played ends at the pins. So
// the whole way from iOS can be measured without a sound. tests/sound.c.
#include "coral_ufs_profile.h"
#if CORAL_AUDIO
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/systm.h>
#include <sys/board/audio.h>
#include "kernel.h"
#include "board.h"

extern bool coral_dsp_apr(uint8_t service,uint16_t port,uint32_t token,uint32_t opcode,const void *payload,uint32_t length,
                          uint32_t wait_ms,struct hakios_apr_answer *answer);    // coral_audio.c
extern void coral_dsp_apr_events(hakios_apr_events_t handler);

static const struct hakios_board *coral_sound_board(void)
{
    static const struct hakios_board b={
        .pins={.tlmm=0x03d00000},                       // Its south tile. All four pins are there
        .smmu={.apps=0x15000000,.audio_stream={0x1b21,0}},
        .speaker={.tdm=2,.sound_pin={133,134,135,131},.sound_function=1},
    };
    return &b;
}

static unsigned coral_sound_level;
static bool coral_sound_argument(const char *name,void *to,int bytes)
{
    static const struct { const char *name; uint32_t value; } fixed[]={
        {"sound_secs",3},{"sound_pause",0},{"sound_gain",0},
    };
    uint32_t v=coral_sound_level;
    bool found=!strcmp(name,"sound");
    for (unsigned i=0;!found && i<sizeof(fixed)/sizeof(fixed[0]);i++)
        if (!strcmp(name,fixed[i].name)) { v=fixed[i].value; found=true; }
    if (found) memcpy(to,&v,bytes<4 ? (size_t)bytes : 4);
    return found;
}

// In the place of the amplifiers' driver: always well, never touched.
static bool absent_prepare(__unused const uint8_t *file,__unused uint64_t size) { return true; }
static bool absent_start(void) { return true; }
static bool absent_volume(__unused uint32_t below,__unused uint32_t ms) { return true; }
static bool absent_healthy(void) { return true; }
static void absent_stop(void) {}
static uint32_t absent_monitor(__unused bool tell) { return 0; }
static const uint8_t *absent_file(__unused const char *name,uint64_t *size)
{
    static const uint8_t none[1];
    *size=sizeof(none);
    return none;
}

#define CORAL_SOUND 1
#define CLOCK_ATTRIBUTE 1                               // qcom,msm-cpudai-tdm-clk-attribute
#define SLOTS 4                                         // ...-clk-rate: 6.144 MHz is 4 slots of 32 bits
#define INVERT_SYNC 0                                   // ...-invert-sync

#define hakios_board coral_sound_board
#define hakios_board_has(feature) true
#undef PE_parse_boot_argn
#define PE_parse_boot_argn coral_sound_argument
#define hakios_adsp_apr coral_dsp_apr
#define hakios_adsp_apr_events coral_dsp_apr_events
#define hakios_adsp_fw_file absent_file
#define hakios_adsp_fw_free(data,size) ((void)(data))
#define hakios_speaker_prepare absent_prepare
#define hakios_speaker_start absent_start
#define hakios_speaker_volume absent_volume
#define hakios_speaker_healthy absent_healthy
#define hakios_speaker_stop absent_stop
#define hakios_speaker_monitor absent_monitor
#define hakios_speaker_quiesce absent_stop
#define hakios_sound_dsp_up coral_sound_up
#define hakios_sound_dsp_down coral_sound_down
#define hakios_sound_quiesce coral_sound_quiesce
#define hakios_audio_dsp_memory coral_audio_dsp_memory
#define hakios_audio_dsp_memory_put coral_audio_dsp_memory_put
#include "sound.c"

// From coral_audio.c's thread, with the DSP on. 1 runs the port's clocks for
// three seconds, 2 has the DSP take a tone, 4 is what iOS plays, 0 stops that.
bool coral_sound_run(unsigned what);
bool coral_sound_run(unsigned what)
{
    if (!what) { coral_sound_down(); return true; }
    if (what!=1 && what!=2 && what!=4) return false;
    lck_mtx_lock(&sound_lock);
    bool busy=running && !taken_down;
    if (!busy) {
        running=stopping=taken_down=cut_off=false;
        written_done=write_errors=underflows=ring_head=ring_tail=0;
        last_sound_us=0;
        coral_sound_level=what;
    }
    lck_mtx_unlock(&sound_lock);
    if (busy) return false;
    coral_sound_up();
    return running;
}
#endif
