// SPDX-License-Identifier: APSL-2.0
// Inserted into every app. CoreMotion joins the motion sensors inside the app, and on an
// iPhone 11 it leaves that to the sensor processor, which is not here: the Compass app's
// dial stood still. It has the code of iPhones without one too. The same changes as in
// locationd (user/location.c), in its own copy of the code. Adapted from HakiOS
// inject_locationd_gnss.c, 2026-12-29, see NOTICE.md.
#include <mach-o/dyld.h>
#include "compass.h"
#include "trace.h"

#define CORE_MOTION 0x1a8746000UL
extern const void *_dyld_get_shared_cache_range(size_t *);

// 24B156's shared cache, before the slide.
static const struct coral_words words[]={
    {0x1a87744bc,1,{0x34000160},{0x1400000b}}, // the compass from the raw sensors
    {0x1a87623c0,1,{0x37202960},{0x14000003}}, // 6 axes
    {0x1a8762420,1,{0x37281100},{0xd503201f}}, // 9 axes
    {0x1a876250c,1,{0x374812a0},{0xd503201f}}, // the gyroscope alone, started, stopped and asked for
    {0x1a874daf0,1,{0x374809e0},{0xd503201f}},
    {0x1a877a9a4,1,{0x37480d60},{0xd503201f}},
    // DeviceMotionUseThrottledInterval on: 20 ms for a reading of the gyroscope, as in
    // locationd. The sensor gives 52 a second, and with 5 ms each a turn counted for a quarter.
    {0x1a8774c18,1,{0x39404108},{0x52800028}},
};
enum { WORDS=sizeof(words)/sizeof(*words) };
static const struct compass_code compass={0x1e4c5d380,0x1a88d3eac,0x1a88d0ab8,0x6db63bef,0xa9ba6ffc,false};
static const struct trace_place places[]={{0x1a8747000,0x1a8ac7000}};
static uintptr_t slide;

// Only an app that has CoreMotion pays for the changed pages.
static void image_added(const struct mach_header *image,intptr_t ignored)
{
    (void)ignored;
    static bool done;
    if ((uintptr_t)image!=CORE_MOTION+slide || done) return;
    done=true;
    trace_places=places;
    trace_count=1;
    trace_slide=slide;
    trace_start();
    unsigned good=0;
    // All or none: half of them would mix the two ways.
    for (unsigned i=0;i<WORDS;i++) good+=!memcmp((const void *)(words[i].at+slide),words[i].was,sizeof(uint32_t));
    if (good==WORDS) for (unsigned i=good=0;i<WORDS;i++) good+=coral_words_put(&words[i],slide)==CORAL_WORDS_PUT;
    int turn=coral_words_put(&coral_orientation_words,slide);
    bool kept=compass_start(&compass,slide);
    motion_note("motion: %u of %d places, orientation %d, compass calibration %s",good,WORDS,turn,kept ? "read" : "not read");
}

__attribute__((constructor)) static void coral_apps_start(void)
{
    size_t length;
    const void *cache=_dyld_get_shared_cache_range(&length);
    if (!cache || !motion_wanted()) return;
    slide=(uintptr_t)cache-CORAL_CACHE_BASE;
    _dyld_register_func_for_add_image(image_added);
}
