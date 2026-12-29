// SPDX-License-Identifier: APSL-2.0
// Linked into backboardd's library. backboardd is iOS's event server. The
// kernel has the phone's sensors from the sensor processor, and here they
// become the services that an iPhone's own processor would offer. Adapted from
// HakiOS inject.c (the part "the motion sensors"), 2026-12-29, see NOTICE.md.
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdlib.h>
#include <unistd.h>
#include "motion.h"
#include "motion_note.h"
#include "trace.h"
#include "words.h"

// IOKit's event system, the part without a public header.
typedef struct __IOHIDEvent *IOHIDEventRef;
typedef struct __IOHIDEventSystemClient *IOHIDEventSystemClientRef;
typedef struct __IOHIDServiceClient *IOHIDServiceClientRef;
struct hid_callbacks {
    uint64_t version;
    void (*notification)(void *,void *,IOHIDServiceClientRef,uint32_t,CFDictionaryRef);
    Boolean (*set)(void *,void *,IOHIDServiceClientRef,CFStringRef,CFTypeRef);
    CFTypeRef (*copy)(void *,void *,IOHIDServiceClientRef,CFStringRef);
    IOHIDEventRef (*event)(void *,void *,IOHIDServiceClientRef,uint32_t,IOHIDEventRef,uint32_t);
    int (*output)(void *,void *,IOHIDServiceClientRef,IOHIDEventRef);
    CFTypeRef (*matching)(void *,void *,IOHIDServiceClientRef,CFDictionaryRef);
};
extern IOHIDEventSystemClientRef IOHIDEventSystemClientCreateWithType(CFAllocatorRef,int,CFDictionaryRef);
extern void IOHIDEventSystemClientScheduleWithDispatchQueue(IOHIDEventSystemClientRef,dispatch_queue_t);
extern IOHIDServiceClientRef IOHIDVirtualServiceClientCreateWithCallbacks(IOHIDEventSystemClientRef,CFDictionaryRef,
    const struct hid_callbacks *,void *,void *);
extern Boolean IOHIDVirtualServiceClientRemove(IOHIDServiceClientRef);
extern Boolean IOHIDVirtualServiceClientDispatchEvent(IOHIDServiceClientRef,IOHIDEventRef);
extern IOHIDEventRef IOHIDEventCreateDeviceOrientationEventWithUsage(CFAllocatorRef,uint64_t,uint32_t,uint32_t);
extern IOHIDEventRef IOHIDEventCreateVendorDefinedEvent(CFAllocatorRef,uint64_t,uint32_t,uint32_t,uint32_t,
    const uint8_t *,CFIndex,uint32_t);
extern IOHIDEventRef IOHIDEventCreateAccelerometerEvent(CFAllocatorRef,uint64_t,double,double,double,uint32_t);
extern IOHIDEventRef IOHIDEventCreateGyroEvent(CFAllocatorRef,uint64_t,double,double,double,uint32_t);
extern IOHIDEventRef IOHIDEventCreateCompassEvent(CFAllocatorRef,uint64_t,double,double,double,uint32_t);
extern IOHIDEventRef IOHIDEventCreateAmbientLightSensorEvent(CFAllocatorRef,uint64_t,uint32_t,uint32_t);
extern IOHIDEventRef IOHIDEventCreateProximtyEvent(CFAllocatorRef,uint64_t,uint32_t,uint32_t); // (sic)
extern void IOHIDEventAppendEvent(IOHIDEventRef,IOHIDEventRef,uint32_t);
extern const void *_dyld_get_shared_cache_range(size_t *);

// The raw sensors have the kernel's numbers. The orientation comes after them:
// CoreMotion looks for an accelerometer when the orientation shows up.
enum { ORIENTATION=3, LIGHT, PROXIMITY, WAKE, SERVICES };
static struct service {
    const char *name,*extra;
    int page,usage,value;
    IOHIDServiceClientRef client;
    CFMutableDictionaryRef properties;
    IOHIDEventRef last;           // what a client that starts later asks for
    volatile bool opened;
    volatile int interval,asked;  // "ReportInterval" in microseconds, and how often it was set
    volatile int detect,modes;    // "DetectionMode" of the proximity sensor, 0 off
} services[SERVICES]={
#define SERVICE(n,p,u,...) {.name="Coral " n,.page=p,.usage=u,__VA_ARGS__}
    [MOTION_ACCEL]=SERVICE("accelerometer",0xff00,3),
    [MOTION_GYRO]=SERVICE("gyroscope",0xff00,9),
    [MOTION_COMPASS]=SERVICE("compass",0xff00,0xa),
    [ORIENTATION]=SERVICE("device orientation",0x20,0x8a),
    [LIGHT]=SERVICE("ambient light sensor",0xff00,4,.extra="ALSSensorType",.value=0), // no colour channels
    [PROXIMITY]=SERVICE("proximity sensor",0xff00,8,.extra="Placement",.value=1),     // at the top of the display
    [WAKE]=SERVICE("wake gesture",0xff0c,3),
};

static bool number_of(CFTypeRef value,int *to)
{
    return value && CFGetTypeID(value)==CFNumberGetTypeID() && CFNumberGetValue(value,kCFNumberIntType,to);
}

static Boolean hid_set(void *target,void *refcon,IOHIDServiceClientRef client,CFStringRef key,CFTypeRef value)
{
    (void)target; (void)client;
    struct service *s=refcon;
    int n=0;
    if (!key || !value) return true;
    if (CFEqual(key,CFSTR("DeviceOpenedByEventSystem"))) {
        if (CFEqual(value,kCFBooleanTrue)) s->opened=true;
    } else if (CFEqual(key,CFSTR("ReportInterval")) && number_of(value,&n)) {
        s->interval=n;
        s->asked++;
    } else if (CFEqual(key,CFSTR("DetectionMode")) && number_of(value,&n)) {
        s->detect=n;
        s->modes++;
    }
    return true;
}

static CFTypeRef hid_copy(void *target,void *refcon,IOHIDServiceClientRef client,CFStringRef key)
{
    (void)target; (void)client;
    CFTypeRef value=CFDictionaryGetValue(((struct service *)refcon)->properties,key);
    return value ? CFRetain(value) : NULL;
}

static pthread_mutex_t last_lock=PTHREAD_MUTEX_INITIALIZER;
static IOHIDEventRef hid_event(void *target,void *refcon,IOHIDServiceClientRef client,uint32_t type,IOHIDEventRef matching,
                               uint32_t options)
{
    (void)target; (void)client; (void)type; (void)matching; (void)options;
    pthread_mutex_lock(&last_lock);
    IOHIDEventRef last=((struct service *)refcon)->last;
    if (last) CFRetain(last);
    pthread_mutex_unlock(&last_lock);
    return last;
}

static void hid_notice(void *target,void *refcon,IOHIDServiceClientRef client,uint32_t type,CFDictionaryRef property)
{
    (void)target; (void)refcon; (void)client; (void)type; (void)property;
}

static void put_number(CFMutableDictionaryRef to,CFStringRef key,int value)
{
    CFNumberRef n=CFNumberCreate(NULL,kCFNumberIntType,&value);
    CFDictionarySetValue(to,key,n);
    CFRelease(n);
}

static CFMutableDictionaryRef dictionary(void)
{
    return CFDictionaryCreateMutable(NULL,0,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
}

// The event server is this program and may still be starting. A service made too
// early is never opened, so it is made again until the server has taken it.
static bool make_service(IOHIDEventSystemClientRef system,struct service *s)
{
    static const struct hid_callbacks callbacks={.version=2,.notification=hid_notice,.set=hid_set,.copy=hid_copy,.event=hid_event};
    CFMutableDictionaryRef p=dictionary(),pair=dictionary();
    put_number(pair,CFSTR("DeviceUsagePage"),s->page);
    put_number(pair,CFSTR("DeviceUsage"),s->usage);
    CFArrayRef pairs=CFArrayCreate(NULL,(const void **)&pair,1,&kCFTypeArrayCallBacks);
    put_number(p,CFSTR("PrimaryUsagePage"),s->page);
    put_number(p,CFSTR("PrimaryUsage"),s->usage);
    put_number(p,CFSTR("DeviceUsagePage"),s->page);
    put_number(p,CFSTR("DeviceUsage"),s->usage);
    put_number(p,CFSTR("VendorID"),0);
    put_number(p,CFSTR("ProductID"),0);
    CFDictionarySetValue(p,CFSTR("DeviceUsagePairs"),pairs);
    CFDictionarySetValue(p,CFSTR("Built-In"),kCFBooleanTrue);
    CFDictionarySetValue(p,CFSTR("Transport"),CFSTR("SPI"));
    CFDictionarySetValue(p,CFSTR("Manufacturer"),CFSTR("Coral"));
    CFStringRef name=CFStringCreateWithCString(NULL,s->name,kCFStringEncodingUTF8);
    CFDictionarySetValue(p,CFSTR("Product"),name);
    CFRelease(name);
    if (s->extra) {
        name=CFStringCreateWithCString(NULL,s->extra,kCFStringEncodingUTF8);
        put_number(p,name,s->value);
        CFRelease(name);
    }
    CFRelease(pairs);
    CFRelease(pair);
    s->properties=p;
    for (int attempt=0;attempt<20;attempt++) {
        s->opened=false;
        IOHIDServiceClientRef made=IOHIDVirtualServiceClientCreateWithCallbacks(system,p,&callbacks,NULL,s);
        if (!made) return false;
        for (int i=0;i<40 && !s->opened;i++) usleep(50000);
        if (s->opened) { s->client=made; return true; }
        IOHIDVirtualServiceClientRemove(made);
        CFRelease(made);
    }
    return false;
}

static void dispatch_event(struct service *s,IOHIDEventRef event,bool keep)
{
    if (!event) return;
    IOHIDVirtualServiceClientDispatchEvent(s->client,event);
    if (keep) {
        pthread_mutex_lock(&last_lock);
        IOHIDEventRef before=s->last;
        s->last=event;
        pthread_mutex_unlock(&last_lock);
        event=before;
    }
    if (event) CFRelease(event);
}

// ---- the feed, on a queue of its own ------------------------------------------------

#define IDLE_MS 100  // the ring holds 600 ms of the fastest sensor
#define RAW_MS 20    // while an app reads the raw sensors

static struct {
    dispatch_source_t timer;
    uint32_t seen[MOTION_SENSORS],lux;
    int wanted,near,modes,asked,said,interval[MOTION_COMPASS+1];
    unsigned wakes;
    uint64_t told_ms,light_ms;
    struct motion_facing facing;
    struct motion_lift lift;
} feed={.wanted=-1,.near=-1};

static uint64_t milliseconds(uint64_t ticks)
{
    static mach_timebase_info_data_t base;
    if (!base.denom) mach_timebase_info(&base);
    return ticks*base.numer/base.denom/1000000;
}

static void pace(unsigned ms)
{
    dispatch_source_set_timer(feed.timer,dispatch_time(DISPATCH_TIME_NOW,ms*NSEC_PER_MSEC),ms*NSEC_PER_MSEC,ms*NSEC_PER_MSEC/10);
}

// The accelerometer and the light run always, as an iPhone's processor has them,
// and the steps. The others run while someone asks: the proximity sensor shines.
static void follow_clients(void)
{
    int want=1<<MOTION_ACCEL|1<<MOTION_LIGHT|1<<MOTION_STEPS;
    bool raw=false,before=false;
    for (int s=MOTION_ACCEL;s<=MOTION_COMPASS;s++) {
        int now=services[s].interval;
        before|=feed.interval[s]>0;
        raw|=now>0;
        if (now!=feed.interval[s]) motion_note("%s: every %d us",services[s].name,now);
        feed.interval[s]=now;
        if (now>0) want|=1<<s;
    }
    if (services[PROXIMITY].detect>0) want|=1<<MOTION_PROXIMITY;
    if (want!=feed.wanted && !sysctlbyname("kern.hakios.sensors_wanted",NULL,NULL,&want,sizeof(want))) feed.wanted=want;
    if (raw!=before) pace(raw ? RAW_MS : IDLE_MS);
}

static void send_orientation(uint64_t now)
{
    // locationd takes the child's eight bytes as the sample's time and drops an old one.
    IOHIDEventRef event=IOHIDEventCreateDeviceOrientationEventWithUsage(NULL,now,0x64+(uint32_t)feed.facing.now,0);
    IOHIDEventRef time=IOHIDEventCreateVendorDefinedEvent(NULL,now,0xff15,2,0,(const uint8_t *)&now,sizeof(now),0);
    if (event && time) IOHIDEventAppendEvent(event,time,0);
    if (time) CFRelease(time);
    dispatch_event(&services[ORIENTATION],event,true);
}

// CoreMotion in SpringBoard reads packets of type 6 from the sensor processor:
// the notice, two poses, the mode, the host awake, the orientation, three bytes
// of configuration and two times in microseconds.
static void send_wake(int notice,uint64_t now)
{
    int o=feed.facing.now;
    uint8_t packet[26]={6,(uint8_t)notice,0,1,1,1,(uint8_t)(o>=1 && o<=4 ? o : 1)};
    uint64_t us=milliseconds(now)*1000;
    memcpy(packet+10,&us,sizeof(us));
    memcpy(packet+18,&us,sizeof(us));
    dispatch_event(&services[WAKE],IOHIDEventCreateVendorDefinedEvent(NULL,now,0xff0c,3,0,packet,sizeof(packet),0),false);
    if (feed.wakes++<20) motion_note("raise to wake: %s",notice==1 ? "raised" : "laid down");
}

static void feed_raw(const struct motion_ring *r,uint64_t now)
{
    for (int s=MOTION_ACCEL;s<=MOTION_COMPASS;s++) {
        uint32_t first;
        unsigned n=motion_fresh(r->count[s],&feed.seen[s],&first);
        for (unsigned i=0;i<n;i++) {
            unsigned at=(first+i-1)%MOTION_RING;
            const uint32_t *v=r->sample[s][at].v;
            uint64_t time=r->sample[s][at].time;
            double x=motion_float(v[0]),y=motion_float(v[1]),z=motion_float(v[2]);
            if (s==MOTION_ACCEL) {
                x/=-MOTION_G; y/=-MOTION_G; z/=-MOTION_G;
                motion_orientation(&feed.facing,x,y,z);
                int notice=motion_raise(&feed.lift,x,y,z);
                if (notice) send_wake(notice,now);
            }
            // CoreMotion takes degrees a second (0x1a876ddb0 multiplies by pi/180), the
            // sensor processor gives radians. In radians the compass lagged every turn.
            if (s==MOTION_GYRO) { x*=MOTION_DEGREES; y*=MOTION_DEGREES; z*=MOTION_DEGREES; }
            if (services[s].interval<=0) continue;
            dispatch_event(&services[s],
                s==MOTION_ACCEL ? IOHIDEventCreateAccelerometerEvent(NULL,time,x,y,z,0) :
                s==MOTION_GYRO ? IOHIDEventCreateGyroEvent(NULL,time,x,y,z,0) : IOHIDEventCreateCompassEvent(NULL,time,x,y,z,0),false);
        }
    }
}

static void feed_light(const struct motion_ring *r,uint64_t now)
{
    uint32_t count=r->count[MOTION_LIGHT],first;
    bool fresh=motion_fresh(count,&feed.seen[MOTION_LIGHT],&first)!=0;
    if (!count || (!fresh && (services[LIGHT].interval<=0 || milliseconds(now)-feed.light_ms<1000))) return;
    float lux=motion_float(r->sample[MOTION_LIGHT][(count-1)%MOTION_RING].v[0]);
    feed.lux=lux>0 ? (uint32_t)(lux+.5f) : 0;
    feed.light_ms=milliseconds(now);
    dispatch_event(&services[LIGHT],IOHIDEventCreateAmbientLightSensorEvent(NULL,now,feed.lux,0),true);
}

// Near or far when it changes, and at once when a client switches detection on.
// 0x40 is the bit that a call looks at, 0x400 the one for a pocket.
static void feed_proximity(const struct motion_ring *r,uint64_t now)
{
    const struct service *s=&services[PROXIMITY];
    uint32_t count=r->count[MOTION_PROXIMITY],first;
    int near=feed.near<0 ? 0 : feed.near;
    bool again=s->modes!=feed.modes;
    feed.modes=s->modes;
    if (motion_fresh(count,&feed.seen[MOTION_PROXIMITY],&first)) near=r->sample[MOTION_PROXIMITY][(count-1)%MOTION_RING].v[0]!=0;
    if (again) motion_note("proximity: mode %d",s->detect);
    if (s->detect<=0 || (near==feed.near && !again)) return;
    if (near!=feed.near) motion_note("proximity: %s",near ? "near" : "far");
    feed.near=near;
    dispatch_event(&services[PROXIMITY],IOHIDEventCreateProximtyEvent(NULL,now,near ? 0x440 : 0,0),true);
}

static void feed_tick(void *context)
{
    (void)context;
    static struct motion_ring r;
    size_t size=sizeof(r);
    if (sysctlbyname("kern.hakios.motion_ring",&r,&size,NULL,0) || size!=sizeof(r) || r.version!=MOTION_VERSION) return;
    uint64_t now=mach_absolute_time();
    follow_clients();
    feed_raw(&r,now);
    feed_light(&r,now);
    feed_proximity(&r,now);
    // Again once a second. A client that starts later asks an iPhone's processor
    // for the last orientation, and here can only wait for the next one.
    int facing=feed.facing.now,asked=services[ORIENTATION].asked;
    if (!facing || (facing==feed.said && asked==feed.asked && milliseconds(now)-feed.told_ms<1000)) return;
    if (facing!=feed.said) motion_note("orientation %d",facing);
    feed.said=facing;
    feed.asked=asked;
    feed.told_ms=milliseconds(now);
    send_orientation(now);
}

static void *sensors_thread(void *context)
{
    (void)context;
    pthread_setname_np("coral sensors");
    sleep(3); // backboardd gets as far as its event server
    IOHIDEventSystemClientRef system=IOHIDEventSystemClientCreateWithType(NULL,4,NULL); // only sends
    if (!system) { motion_note("no event client"); return NULL; }
    IOHIDEventSystemClientScheduleWithDispatchQueue(system,dispatch_queue_create("coral.sensors",NULL));
    for (int i=0;i<SERVICES;i++) {
        if (make_service(system,&services[i])) continue;
        motion_note("%s was not taken",services[i].name);
        return NULL;
    }
    motion_note("%d services",SERVICES);
    feed.timer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,dispatch_queue_create("coral.motion",NULL));
    dispatch_source_set_event_handler_f(feed.timer,feed_tick);
    pace(IDLE_MS);
    dispatch_resume(feed.timer);
    return NULL;
}

__attribute__((constructor)) static void coral_sensors_start(void)
{
    size_t length;
    pthread_t thread;
    if (strcmp(getprogname(),"backboardd") || !motion_wanted()) return;
    trace_start();
    const void *cache=_dyld_get_shared_cache_range(&length);
    int put=cache ? (int)coral_words_put(&coral_orientation_words,(uintptr_t)cache-CORAL_CACHE_BASE) : -1;
    motion_note("orientation words: %d",put);
    if (put!=CORAL_WORDS_PUT) return; // no orientation is better than no screen
    if (!pthread_create(&thread,NULL,sensors_thread,NULL)) pthread_detach(thread);
}
