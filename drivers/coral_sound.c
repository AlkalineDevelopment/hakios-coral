// SPDX-License-Identifier: APSL-2.0
// What iOS plays, as far as the pins of the speakers' amplifiers: HakiOS's
// board/sound.c with this phone's numbers. Android's name for the port is
// TERT_TDM_RX_0. The numbers are the factory device tree's (qcom,msm-dai-tdm-
// tert-rx, tert_tdm*) and the vendor partition's mixer paths.
//
// The amplifiers are coral_speaker.h's, on whenever iOS plays. phone-usb sound 6 keeps
// them powered down for the rest of the run, so that the whole way from iOS can be tested
// without a sound. In a build without CORAL_CHIPS nothing here has a way to them.
// tests/sound.c.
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
// How far under Android's level the loudest of iOS is, in eighths of a dB, and how often that was changed.
// 16 dB was chosen by ear on 2026-12-30: a ringtone at its full volume, clear on both speakers.
enum { LOUD_FIRST=16, LOUD_LEAST=6, LOUD_MOST=102 };
static uint32_t loud_below=LOUD_FIRST*8,loud_changes;
static bool coral_sound_argument(const char *name,void *to,int bytes)
{
    static const struct { const char *name; uint32_t value; } fixed[]={
        {"sound_secs",3},{"sound_pause",0},{"sound_gain",0},
    };
    uint32_t v=coral_sound_level;
    bool found=!strcmp(name,"sound") || !strcmp(name,"sound_below");
    if (found && name[5]) v=loud_below;
    for (unsigned i=0;!found && i<sizeof(fixed)/sizeof(fixed[0]);i++)
        if (!strcmp(name,fixed[i].name)) { v=fixed[i].value; found=true; }
    if (found) memcpy(to,&v,bytes<4 ? (size_t)bytes : 4);
    return found;
}

#if CORAL_CHIPS
#include "coral_speaker.h"
extern const struct coral_io *coral_chip_pins(void);    // coral_chips.c
static struct coral_speakers speakers={.aloud=true};
// One at a time on their wires: the watcher looks after them while the cable may ask for something.
static LCK_GRP_DECLARE(speakers_group,"coral-speakers");
static LCK_MTX_DECLARE(speakers_lock,&speakers_group);
#define SPEAKERS_DO(type,what) do { lck_mtx_lock(&speakers_lock); type done=(what); lck_mtx_unlock(&speakers_lock); return done; } while (0)
static bool speakers_prepare(__unused const uint8_t *file,__unused uint64_t size) { SPEAKERS_DO(bool,coral_speakers_prepare(&speakers,coral_chip_pins())); }
static bool speakers_start(void) { SPEAKERS_DO(bool,coral_speakers_start(&speakers)); }
static bool speakers_volume(uint32_t below,__unused uint32_t ms) { SPEAKERS_DO(bool,coral_speakers_volume(&speakers,below)); }
static bool speakers_healthy(void) { SPEAKERS_DO(bool,coral_speakers_healthy(&speakers)); }
static void speakers_stop(void)
{
    lck_mtx_lock(&speakers_lock);
    coral_speakers_rest(&speakers);
    lck_mtx_unlock(&speakers_lock);
}
static void speakers_quiesce(void) { coral_speakers_cut(&speakers); }       // On a panic's way out: no lock
#else
// In the place of the amplifiers' driver: always well, never touched.
static bool speakers_prepare(__unused const uint8_t *file,__unused uint64_t size) { return true; }
static bool speakers_start(void) { return true; }
static bool speakers_volume(__unused uint32_t below,__unused uint32_t ms) { return true; }
static bool speakers_healthy(void) { return true; }
static void speakers_stop(void) {}
static void speakers_quiesce(void) {}
#endif
static uint32_t speakers_monitor(__unused bool tell) { return 0; }
// Android's file of settings for them. Ours are in coral_amps.h
static const uint8_t *no_file(__unused const char *name,uint64_t *size)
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
#define hakios_adsp_fw_file no_file
// The watcher follows iOS's volume whenever that has changed, and ours in the same way.
static bool volume_or_loud(uint32_t *under,bool *muted,uint32_t *generation)
{
    bool any=hakios_audio_volume(under,muted,generation);
    *generation+=__atomic_load_n(&loud_changes,__ATOMIC_ACQUIRE);
    return any;
}
#define hakios_audio_volume volume_or_loud
#define hakios_adsp_fw_free(data,size) ((void)(data))
#define hakios_speaker_prepare speakers_prepare
#define hakios_speaker_start speakers_start
#define hakios_speaker_volume speakers_volume
#define hakios_speaker_healthy speakers_healthy
#define hakios_speaker_stop speakers_stop
#define hakios_speaker_monitor speakers_monitor
#define hakios_speaker_quiesce speakers_quiesce
#define hakios_sound_dsp_up coral_sound_up
#define hakios_sound_dsp_down coral_sound_down
#define hakios_sound_quiesce coral_sound_quiesce
#define hakios_audio_dsp_memory coral_audio_dsp_memory
#define hakios_audio_dsp_memory_put coral_audio_dsp_memory_put
#include "sound.c"

// From phone-usb loud N, at once and for this run.
bool coral_sound_loud(unsigned db);
bool coral_sound_loud(unsigned db)
{
    if (db<LOUD_LEAST || db>LOUD_MOST) return false;
    loud_below=below=db*8;                                  // (no lock: a tone holds it as long as it lasts)
    __atomic_add_fetch(&loud_changes,1,__ATOMIC_RELEASE);
    printf("CORAL SPEAKER the loudest is %u dB under Android's level\n",db);
    return true;
}

// From coral_audio.c's thread, with the DSP on. 1 runs the port's clocks for
// three seconds, 2 has the DSP take a tone, 4 is what iOS plays, 0 stops that. 3 is the
// tone through the speakers. 6 keeps the amplifiers off from now on, 5 allows them again.
bool coral_sound_run(unsigned what);
bool coral_sound_run(unsigned what)
{
    if (!what) { coral_sound_down(); return true; }
#if CORAL_CHIPS
    if (what==5 || what==6) {
        lck_mtx_lock(&sound_lock);
        speakers.aloud=what==5;
        if (!speakers.aloud) speakers_stop();
        lck_mtx_unlock(&sound_lock);
        printf("CORAL SPEAKER %s\n",speakers.aloud ? "SOUND MAY BE HEARD FROM NOW ON" : "nothing can be heard");
        return true;
    }
    if (what==3 && !speakers.aloud) { printf("CORAL SPEAKER sound 5 first: nobody has allowed a sound to be heard\n"); return false; }
#else
    if (what==3) return false;
#endif
    if (what>4) return false;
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
