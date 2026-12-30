// SPDX-License-Identifier: MIT
// From the kernel's samples to events, with stand-ins for sysctl and IOKit.
#include <assert.h>
#include <stdio.h>
#include <sys/types.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>

#define _dyld_get_shared_cache_range test_cache_declared
#define COMPASS_FILE "coral-compass-test"
#include "../user/sensors.c"
#include "../user/location.c"
// iOS's own, which the host does not have.
bool gps_way_theirs(void) { return false; }

static struct motion_ring ring={.version=MOTION_VERSION};
static int wanted=-1;
static char log_text[4096];
int fake_sysctl(const char *name,void *old,size_t *size,void *new,size_t length)
{
    if (!strcmp(name,"kern.hakios.motion_ring")) { assert(*size==sizeof(ring)); memcpy(old,&ring,sizeof(ring)); }
    else if (!strcmp(name,"kern.hakios.sensors_wanted")) { assert(length==4); memcpy(&wanted,new,4); }
    else if (!strcmp(name,"kern.hakios.sensors_note")) { assert(length<96); strncat(log_text,new,length); strcat(log_text,"\n"); }
    else return -1;
    return 0;
}
const void *test_cache_declared(size_t *n) { *n=0; return NULL; }

// An event is a CFString that says what it is.
static char sent[65536];
static IOHIDEventRef made(const char *format,...)
{
    char text[200];
    va_list v;
    va_start(v,format);
    vsnprintf(text,sizeof(text),format,v);
    va_end(v);
    return (IOHIDEventRef)CFStringCreateWithCString(NULL,text,kCFStringEncodingUTF8);
}
IOHIDEventSystemClientRef IOHIDEventSystemClientCreateWithType(CFAllocatorRef a,int t,CFDictionaryRef d) { (void)a; (void)t; (void)d; return NULL; }
void IOHIDEventSystemClientScheduleWithDispatchQueue(IOHIDEventSystemClientRef s,dispatch_queue_t q) { (void)s; (void)q; }
static unsigned creations,removals,refuse;
IOHIDServiceClientRef IOHIDVirtualServiceClientCreateWithCallbacks(IOHIDEventSystemClientRef c,CFDictionaryRef p,
    const struct hid_callbacks *k,void *target,void *refcon)
{
    (void)c;
    creations++;
    assert(k->version==2 && CFDictionaryGetValue(p,CFSTR("DeviceUsagePairs")));
    if (creations>refuse) k->set(target,refcon,NULL,CFSTR("DeviceOpenedByEventSystem"),kCFBooleanTrue);
    CFTypeRef builtin=k->copy(target,refcon,NULL,CFSTR("Built-In"));
    assert(builtin==kCFBooleanTrue && !k->copy(target,refcon,NULL,CFSTR("Unknown")));
    return (IOHIDServiceClientRef)CFStringCreateWithCString(NULL,((struct service *)refcon)->name,kCFStringEncodingUTF8);
}
Boolean IOHIDVirtualServiceClientRemove(IOHIDServiceClientRef s) { assert(s); removals++; return true; }
Boolean IOHIDVirtualServiceClientDispatchEvent(IOHIDServiceClientRef s,IOHIDEventRef e)
{
    char text[200];
    assert(s && CFStringGetCString((CFStringRef)e,text,sizeof(text),kCFStringEncodingUTF8));
    strcat(sent,text);
    strcat(sent,"\n");
    return true;
}
IOHIDEventRef IOHIDEventCreateDeviceOrientationEventWithUsage(CFAllocatorRef a,uint64_t t,uint32_t u,uint32_t o) { (void)a; (void)t; (void)o; return made("facing %#x",u); }
IOHIDEventRef IOHIDEventCreateVendorDefinedEvent(CFAllocatorRef a,uint64_t t,uint32_t p,uint32_t u,uint32_t v,const uint8_t *d,CFIndex n,uint32_t o)
{
    (void)a; (void)v; (void)o;
    if (p==0xff15) { assert(u==2 && n==8 && !memcmp(d,&t,8)); return made("time"); }
    assert(p==0xff0c && u==3 && n==26 && d[0]==6 && d[3]==1 && d[6]>=1 && d[6]<=4);
    return made("wake %d",d[1]);
}
IOHIDEventRef IOHIDEventCreateAccelerometerEvent(CFAllocatorRef a,uint64_t t,double x,double y,double z,uint32_t o) { (void)a; (void)o; return made("accel %llu %.2f %.2f %.2f",t,x,y,z); }
IOHIDEventRef IOHIDEventCreateGyroEvent(CFAllocatorRef a,uint64_t t,double x,double y,double z,uint32_t o) { (void)a; (void)o; return made("gyro %llu %.2f %.2f %.2f",t,x,y,z); }
IOHIDEventRef IOHIDEventCreateCompassEvent(CFAllocatorRef a,uint64_t t,double x,double y,double z,uint32_t o) { (void)a; (void)o; return made("compass %llu %.2f %.2f %.2f",t,x,y,z); }
IOHIDEventRef IOHIDEventCreateAmbientLightSensorEvent(CFAllocatorRef a,uint64_t t,uint32_t l,uint32_t o) { (void)a; (void)t; (void)o; return made("light %u",l); }
IOHIDEventRef IOHIDEventCreateProximtyEvent(CFAllocatorRef a,uint64_t t,uint32_t m,uint32_t o) { (void)a; (void)t; (void)o; return made("near %#x",m); }
void IOHIDEventAppendEvent(IOHIDEventRef p,IOHIDEventRef c,uint32_t o) { assert(p && c && !o); }

static void sample(int s,float x,float y,float z)
{
    uint32_t at=ring.count[s]++%MOTION_RING;
    float v[3]={x,y,z};
    memcpy(ring.sample[s][at].v,v,sizeof(v));
    ring.sample[s][at].time=1000+ring.count[s];
}
static unsigned count(const char *what)
{
    unsigned n=0;
    for (const char *p=sent;(p=strstr(p,what));p+=strlen(what)) n++;
    return n;
}
static void hold(double seconds,float x,float y,float z)
{
    for (int i=0;i<seconds*MOTION_HZ;i++) { sample(MOTION_ACCEL,x,y,z); if (i%5==4) feed_tick(NULL); }
    feed_tick(NULL);
}
static void ask(int s,CFStringRef key,int value)
{
    CFNumberRef n=CFNumberCreate(NULL,kCFNumberIntType,&value);
    hid_set(NULL,&services[s],NULL,key,n);
    CFRelease(n);
}

// A stand-in for Apple's calibrator: the level at 0x14 and the offsets at 0x48.
static unsigned fed,given;
static const void *sample_seen,*attitude_seen;
static void fake_feed(void *c,const void *sample,const void *attitude,double *more)
{
    (void)c; (void)sample; (void)attitude; (void)more;
    fed++;
}
static void fake_set(void *c,const void *offset,const int32_t *level,const void *sample,const void *attitude)
{
    given++;
    memcpy((uint8_t *)c+0x14,level,4);
    memcpy((uint8_t *)c+0x48,(const uint8_t *)offset+8,12);
    sample_seen=sample;
    attitude_seen=attitude;
}

static void test_compass(void)
{
    static _Alignas(16384) void *table[2048];
    static uint8_t one[0x100],two[0x100];
    int32_t level=3;
    float bias[3]={-67.25f,4.5f,-72.75f};
    double more=0;
    table[4]=(void *)fake_feed;
    struct compass_code code={(uint64_t)&table[4],(uint64_t)fake_feed,(uint64_t)fake_set,
        ((const uint32_t *)fake_feed)[1],((const uint32_t *)fake_set)[1],true};
    unlink(COMPASS_FILE);
    struct compass_code other=code;
    other.feed_word^=1;
    assert(!compass_start(&other,0) && table[4]==(void *)fake_feed);
    assert(compass_start(&code,0) && table[4]==(void *)compass_feed);
    // Nothing kept: iOS begins as ever, and what it finds is written down.
    calibrator_feed feed=(calibrator_feed)table[4];
    feed(one,"s","a",&more);
    assert(fed==1 && !given);
    memcpy(one+0x14,&level,4);
    memcpy(one+0x48,bias,12);
    feed(one,"s","a",&more);
    struct compass_kept k={0};
    for (int i=0;i<200 && access(COMPASS_FILE,F_OK);i++) usleep(10000);
    int fd=open(COMPASS_FILE,O_RDONLY);
    struct stat st;
    assert(fd>=0 && read(fd,&k,sizeof(k))==sizeof(k) && !fstat(fd,&st) && (st.st_mode&0777)==0644);
    close(fd);
    assert(k.level==3 && !memcmp(k.bias,bias,12) && !given);
    // Another program's new calibrator gets it from the file, once.
    memset(&compass_kept,0,sizeof(compass_kept));
    static const char sample[]="sample",attitude[]="attitude";
    feed(two,sample,NULL,&more);
    assert(!given);
    usleep(600000);
    feed(two,sample,attitude,&more);
    assert(given==1 && sample_seen==sample && attitude_seen==attitude && !memcmp(two+0x48,bias,12) && two[0x14]==3);
    // iOS threw it away while it ran, for a magnet nearby. That stays its decision.
    memset(two+0x14,0,4);
    feed(two,sample,attitude,&more);
    assert(given==1);
    // A file cut short is no calibration.
    assert(!truncate(COMPASS_FILE,7));
    memset(&compass_kept,0,sizeof(compass_kept));
    memset(one,0,sizeof(one));
    feed(one,sample,attitude,&more);
    assert(given==1);
    unlink(COMPASS_FILE);
}

int main(void)
{
    // The third try is the first that the event server takes.
    refuse=2;
    assert(make_service(NULL,&services[0]) && creations==3 && removals==2);
    for (int i=1;i<SERVICES;i++) assert(make_service(NULL,&services[i]));
    feed.timer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,dispatch_get_main_queue());

    feed_tick(NULL); // nothing measured, nothing said
    assert(!*sent && wanted==(1<<MOTION_ACCEL|1<<MOTION_LIGHT|1<<MOTION_STEPS));

    // Flat on its back Android reads +9.8 on z. Portrait is +9.8 on y, and
    // with the right edge up +9.8 on x.
    hold(2,0,0,9.8f);
    assert(feed.facing.now==5 && strstr(sent,"facing 0x69") && !count("wake"));
    hold(1,0,9.6f,2);
    assert(feed.facing.now==1 && strstr(sent,"facing 0x65") && count("wake 1")==1 && !count("wake 2"));
    hold(.1,9.8f,0,0); // a shake
    assert(feed.facing.now==1);
    hold(1,9.8f,0,0);
    assert(feed.facing.now==3 && strstr(sent,"facing 0x67"));
    hold(1,-9.8f,0,0);
    assert(feed.facing.now==4);
    hold(1,-7,7,0); // half way, the last one stands
    assert(feed.facing.now==4);
    hold(3,0,0,9.8f);
    assert(feed.facing.now==5 && count("wake 2")==1 && count("wake 1")==1);
    hold(3,9.8f,0,0); // carried off sideways, and only then upright
    hold(2,0,9.6f,2);
    assert(count("wake 1")==1 && !count("accel"));

    // Raw samples only to someone who asks, each one once and with its own time.
    *sent=0;
    ask(MOTION_ACCEL,CFSTR("ReportInterval"),10000);
    ask(MOTION_GYRO,CFSTR("ReportInterval"),10000);
    feed_tick(NULL);
    assert(wanted&1<<MOTION_GYRO && !(wanted&1<<MOTION_COMPASS));
    for (int i=0;i<3;i++) sample(MOTION_ACCEL,0,0,9.80665f);
    sample(MOTION_GYRO,1,2,3);
    feed_tick(NULL);
    feed_tick(NULL);
    assert(count("accel")==3 && strstr(sent,"0.00 -1.00\n") && count("gyro 1001 57.30 114.59 171.89")==1);
    for (int i=0;i<100;i++) sample(MOTION_GYRO,(float)i,0,0); // more than the ring holds
    *sent=0;
    feed_tick(NULL);
    assert(count("gyro")==MOTION_RING && strstr(sent,"gyro 1070 3896.11") && strstr(sent,"gyro 1101 5672.28"));
    ask(MOTION_GYRO,CFSTR("ReportInterval"),0);
    feed_tick(NULL);
    assert(!(wanted&1<<MOTION_GYRO));

    *sent=0;
    sample(MOTION_LIGHT,73.288f,0,0);
    feed_tick(NULL);
    feed_tick(NULL);
    assert(count("light 73")==1);

    // Whole numbers here, not floats.
    ask(PROXIMITY,CFSTR("DetectionMode"),2);
    feed_tick(NULL);
    assert(wanted&1<<MOTION_PROXIMITY && count("near 0")==1);
    ring.sample[MOTION_PROXIMITY][ring.count[MOTION_PROXIMITY]++%MOTION_RING].v[0]=1;
    feed_tick(NULL);
    feed_tick(NULL);
    assert(count("near 0x440")==1 && strstr(log_text,"proximity: near"));
    ask(PROXIMITY,CFSTR("DetectionMode"),0);
    feed_tick(NULL);
    assert(!(wanted&1<<MOTION_PROXIMITY));
    ring.version=2; // another kernel
    *sent=0;
    feed_tick(NULL);
    assert(!*sent);

    struct walk w={0};
    struct step_note s;
    assert(walk_on(&w,1,100,&s) && s.count==1 && s.start==100 && s.cadence==0 && s.active==0);
    assert(walk_on(&w,3,101,&s) && s.cadence==2 && s.start==100 && s.active==1 && fabs(s.stride-.75)<1e-9);
    assert(walk_on(&w,4,200,&s) && s.start==200 && s.cadence==0 && s.active==1); // a new walk
    assert(walk_on(&w,40,201,&s) && s.cadence==4 && fabs(s.stride-1.15)<1e-9);
    assert(!walk_on(&w,2,202,&s) && walk_on(&w,3,203,&s) && s.count==3);

    // The log lines as the compiler packs them.
    char line[200];
    uint8_t packed[256];
    CFStringRef key=CFSTR("PrimaryUsage");
#define LINE(...) (trace_line(line,sizeof(line),FORMAT,packed,(uint32_t)__builtin_os_log_format_buffer_size(__VA_ARGS__)))
#define FORMAT "matching %{public}@ = %{private}@, pair {%{public}d, %{public}d}"
    __builtin_os_log_format(packed,FORMAT,key,(CFStringRef)NULL,65280,-3);
    LINE(FORMAT,key,(CFStringRef)NULL,65280,-3);
    assert(!strcmp(line,"matching PrimaryUsage = null, pair {65280, -3}"));
#undef FORMAT
#define FORMAT "%% %s %.3f|%5.1lf %#x %llu %zu %p"
    __builtin_os_log_format(packed,FORMAT,"text",.5,2.25,255,1ull<<40,(size_t)7,(void *)16);
    LINE(FORMAT,"text",.5,2.25,255,1ull<<40,(size_t)7,(void *)16);
    assert(!strcmp(line,"% text 0.5|2.25 0xff 1099511627776 7 0x10"));
    trace_line(line,sizeof(line),FORMAT,packed,9); // cut short
    assert(!strcmp(line,"% "));
    for (int i=0;i<12;i++) assert(trace_wanted("New orientation"));
    assert(!trace_wanted("New orientation") && !trace_wanted("a wallpaper"));
    // locationd: only the named code, without a look into objects.
    static const struct trace_place places[]={{0x1000,0x1100},{0x3000,0x3004}};
    trace_places=places; trace_count=2; trace_slide=0x4000;
    assert(trace_near(0x5000) && trace_near(0x50fc) && trace_near(0x7000));
    assert(!trace_near(0x4ffc) && !trace_near(0x5100) && !trace_near(0x7004) && !trace_near(0x1000));
    assert(trace_wanted("a wallpaper"));
#undef FORMAT
#define FORMAT "%@ %@"
    __builtin_os_log_format(packed,FORMAT,key,kCFBooleanTrue);
    LINE(FORMAT,key,kCFBooleanTrue);
    assert(!strcmp(line,"PrimaryUsage (object)"));
    trace_places=NULL; trace_count=0;

    // A calibration is kept when iOS is sure of it and it has moved.
    struct compass_kept none={0},good={COMPASS_KEPT,3,{-67.2f,4.9f,-72.7f}},other=good;
    assert(!compass_sound(&none) && compass_sound(&good) && compass_better(&none,&good) && !compass_better(&good,&good));
    other.bias[1]+=.9f;
    assert(!compass_better(&good,&other));
    other.bias[1]+=.2f;
    assert(compass_better(&good,&other));
    other.level=2;
    assert(compass_sound(&other) && !compass_better(&good,&other) && !compass_better(&none,&other));
    other.level=4;
    assert(!compass_sound(&other));
    other=good; other.bias[2]=NAN;
    assert(!compass_sound(&other) && !compass_better(&none,&other));

    // Compared before anything is written.
    static uint32_t code[2] __attribute__((aligned(16384)))={1,2};
    struct coral_words p={(uintptr_t)code,2,{1,3},{5,6}};
    assert(coral_words_put(&p,0)==CORAL_WORDS_OTHER && code[0]==1 && code[1]==2);
    p.now[0]=1; p.now[1]=2;
    assert(coral_words_put(&p,0)==CORAL_WORDS_PUT);
    test_compass();
    puts("motion PASS");
    return 0;
}
