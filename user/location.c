// SPDX-License-Identifier: APSL-2.0
// Inserted into locationd alone. Apps get headings and steps from it.
// Adapted from HakiOS inject_locationd_gnss.c, 2026-12-29, see NOTICE.md, with
// that file's reasons in short.
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <stdlib.h>
#include "compass.h"
#include "trace.h"

// 24B156, before the slide.
static const struct coral_words words[]={
    // An empty bundle path is no location bundle. The original reads through NULL.
    {0x1000578cc,2,{0xeb1602bf,0x54000300},{0xb40003a0,0xd503201f}},
    // A satellite position with fewer than two GPS or BeiDou satellites in its raw
    // measurements counts as faked. The modem gives positions, not measurements.
    {0x101746fc8,1,{0x37000128},{0x14000009}},
    // CLIceController belongs to the GPS device, for the cellular modem of an iPhone.
    // Starting its client waits for that modem for good, and every app that asks
    // locationd anything waits behind it: Maps, and Settings' page of an app. It is
    // not started, and the controller stays disconnected, a state it knows.
    {0x10171fc8c,1,{0x94106a9d},{0xd503201f}},
    // The compass and the fusion of the raw sensors, as on an iPhone without a
    // sensor processor. The others wait for its reports.
    {0x100ae9d1c,1,{0x34000160},{0x1400000b}},
    {0x1011ea958,1,{0x37202800},{0x14000003}},
    {0x1011ea9b8,1,{0x37281100},{0xd503201f}},
    {0x1011eaaa4,1,{0x37481100},{0xd503201f}},
    {0x1011eb224,1,{0x37480480},{0xd503201f}},
    {0x1011e9bf0,1,{0x37480280},{0xd503201f}},
    // Fitness Tracking also asks for an activated phone. The switch alone decides here.
    {0x1003cb7a0,1,{0x3941e677},{0x52800037}},
    // Its own copy of the orientation code, see words.h.
    {0x1004a7af4,10,
     {0x52800068,0xf90013e8,0xf940c260,0xf9400008,0xf9405108,0x9100b7e2,0x9100b7e4,0x910083e5,0x52800401,0x52800063},
     {0x52800063,0xf90013e3,0xf940c260,0xb4000500,0xf9400008,0xf9405108,0x9100b7e2,0x9100b7e4,0x910083e5,0x52800401}},
};
enum { WORDS=sizeof(words)/sizeof(*words) };

static const struct compass_code compass={0x1023ea620,0x100b594c8,0x100b53590,0x6db923e9,0xd10303ff,true};

// The way of a heading, for sensors_log=1.
static const struct trace_place compass_places[]={
    {0x100154d58,0x100155200}, // CLHeadingSubscription::onCompass
    {0x100159df0,0x10015a900},{0x10015bb30,0x10015bc00},{0x100167800,0x100168000}, // CLMagnetometer
    {0x100161abc,0x100161b80},{0x1002321f0,0x100232c00}, // the request
    {0x10081a8c4,0x10081bd00}, // CLCompass6
    {0x100ae9d00,0x100aee000},{0x100b2fe7c,0x100b30600},{0x100b34e00,0x100b35500},{0x100b54000,0x100b54300}, // CLCompassCalculator
    {0x100637400,0x100638000},{0x100aa2604,0x100aa3000},{0x100b640cc,0x100b69000},{0x1011e9000,0x1011ed000}, // CLDeviceMotion
};

static bool program_slide(uintptr_t *slide)
{
    for (uint32_t i=0;i<_dyld_image_count();i++) {
        const struct mach_header *h=_dyld_get_image_header(i);
        if (!h || h->filetype!=MH_EXECUTE) continue;
        *slide=(uintptr_t)_dyld_get_image_vmaddr_slide(i);
        return true;
    }
    return false;
}

// ---- steps --------------------------------------------------------------------------
// CLMotionCoprocessor hands each step record of an iPhone's sensor processor on as a
// shared pointer to a vector. The same is made here, and everything behind it is
// Apple's: distance, pace, the history and Health.

enum { ENTRY=0xc8 };
#define COPROCESSOR 0x10259bf80UL    // the singleton
#define MOTION_LOOP 0x10259e938UL    // its thread's run loop
#define POINTER_TABLE 0x102425710UL  // the shared pointer's virtual table
#define HAND_ON 0x1000917f4UL
#define LET_GO 0x101831d58UL
static const struct { uint64_t at; uint32_t word; } marks[]={
    {0x1000085bc,0x946ccbd9},{0x100008614,0x94022478},{0x10000861c,0x9460a5cf},{0x100051328,0xf9449e68},
};
static uintptr_t slide;

struct walk { uint32_t seen,steps,given; double last,start,active; };
struct step_note { uint32_t count; double now,start,cadence,stride,active; };

// One look at the counter. True when there are new steps to tell.
static bool walk_on(struct walk *w,uint32_t count,double now,struct step_note *out)
{
    if (count<=w->steps) { w->steps=count; return false; } // the counter began again
    double dt=w->last ? now-w->last : 0,cadence=0;
    if (!w->last || dt>10) w->start=now;
    else {
        cadence=dt>0 ? fmin(4,(count-w->steps)/dt) : 0;
        w->active+=dt;
    }
    w->steps=count;
    w->last=now;
    // A first guess of the stride. Apple's estimator corrects it.
    double stride=fmin(1.2,fmax(.5,.35+.2*(cadence>0 ? cadence : 1.8)));
    *out=(struct step_note){count,now,w->start,cadence,stride,w->active};
    return true;
}

static void put(uint8_t *entry,unsigned at,const void *value,size_t bytes) { memcpy(entry+at,value,bytes); }

static void hand_on(const struct step_note *s)
{
    void *(*typed)(size_t,uint64_t)=(void *(*)(size_t,uint64_t))dlsym(RTLD_DEFAULT,"_ZnwmSt19__type_descriptor_t");
    void *(*plain)(size_t)=(void *(*)(size_t))dlsym(RTLD_DEFAULT,"_Znwm");
    void *owner=*(void **)(COPROCESSOR+slide);
    if (!owner || !typed || !plain) return;
    uint64_t *control=typed(0x30,0x1081c00ed926357);
    uint8_t *entry=plain(ENTRY);
    const uint32_t workout=0x1a;
    memset(entry,0,ENTRY);
    put(entry,0x00,&s->now,8);
    put(entry,0x08,&s->now,8);
    put(entry,0x10,&s->start,8);
    put(entry,0x18,&s->count,4);
    put(entry,0x28,&s->stride,8);
    put(entry,0x60,&s->cadence,8);
    put(entry,0x68,&s->active,8);
    put(entry,0xa4,&workout,4);
    control[0]=POINTER_TABLE+slide;
    control[1]=control[2]=0;
    control[3]=(uint64_t)entry;
    control[4]=control[5]=(uint64_t)(entry+ENTRY);
    void *shared[2]={&control[3],control};
    ((void (*)(void *,void *))(HAND_ON+slide))(owner,shared);
    ((void (*)(void *))(LET_GO+slide))(control);
}

static void steps_look(void *context)
{
    (void)context;
    static struct walk w;
    struct motion_latest m;
    struct step_note s;
    size_t size=sizeof(m);
    if (sysctlbyname("kern.hakios.motion",&m,&size,NULL,0) || size!=sizeof(m) || m.version!=MOTION_VERSION ||
        m.sample[MOTION_STEPS].count==w.seen) return;
    CFRunLoopRef loop=NULL;
    CFRunLoopRef *holder=*(CFRunLoopRef **)(MOTION_LOOP+slide);
    if (holder) loop=*holder;
    if (!loop) return; // locationd is still starting, the steps wait
    w.seen=m.sample[MOTION_STEPS].count;
    if (!walk_on(&w,(uint32_t)(motion_float(m.sample[MOTION_STEPS].v[0])+.5f),CFAbsoluteTimeGetCurrent(),&s)) return;
    CFRunLoopPerformBlock(loop,kCFRunLoopDefaultMode,^{ hand_on(&s); });
    CFRunLoopWakeUp(loop);
    if (w.given++<3) motion_note("%u steps handed on",s.count);
}

static bool steps_start(void)
{
    for (unsigned i=0;i<sizeof(marks)/sizeof(*marks);i++)
        if (*(const uint32_t *)(marks[i].at+slide)!=marks[i].word) return false;
    dispatch_source_t timer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,dispatch_queue_create("coral.steps",NULL));
    dispatch_source_set_timer(timer,dispatch_time(DISPATCH_TIME_NOW,5*NSEC_PER_SEC),NSEC_PER_SEC,NSEC_PER_SEC/10);
    dispatch_source_set_event_handler_f(timer,steps_look);
    dispatch_resume(timer);
    return true;
}

__attribute__((constructor)) static void coral_location_start(void)
{
    if (strcmp(getprogname(),"locationd") || !motion_wanted() || !program_slide(&slide)) return;
    trace_places=compass_places;
    trace_count=sizeof(compass_places)/sizeof(*compass_places);
    trace_slide=slide;
    trace_start();
    unsigned good=0;
    for (unsigned i=0;i<WORDS;i++) good+=coral_words_put(&words[i],slide)==CORAL_WORDS_PUT;
    bool steps=steps_start(),kept=compass_start(&compass,slide);
    compass_read();
    motion_note("%u of %d places, steps %s, compass calibration %s",good,WORDS,steps ? "ready" : "off",
        !kept ? "not kept" : compass_sound(&compass_kept) ? "known" : "not known yet");
}

// ---- FairPlay ------------------------------------------------------------------------
// locationd signs what it sends to Apple through fairplayd, which leaves at once on
// this phone. The request is never answered, and the main thread and every app that
// asks for its location wait behind it (run 143). Without the service there is an
// error instead, and locationd goes on without the signature.
extern kern_return_t bootstrap_look_up(mach_port_t,const char *,mach_port_t *);
static kern_return_t look_up(mach_port_t from,const char *name,mach_port_t *port)
{
    if (!name || !strstr(name,"fairplayd")) return bootstrap_look_up(from,name,port);
    if (port) *port=MACH_PORT_NULL;
    return 1102; // BOOTSTRAP_UNKNOWN_SERVICE
}
// How locationd speaks to gpsd. Left to itself it takes the older of two ways, which
// this gpsd does not understand, and gpsd leaves.
extern bool gps_way_theirs(void) __asm__("_$s7CoreGPS11isAvailableSbyF");
static bool gps_way(void) { return true; }
__attribute__((used,section("__DATA,__interpose"))) static const struct { const void *ours,*theirs; } interposed[]={
    {(const void *)look_up,(const void *)bootstrap_look_up},
    {(const void *)gps_way,(const void *)gps_way_theirs},
};
