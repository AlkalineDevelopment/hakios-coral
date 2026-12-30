// SPDX-License-Identifier: MIT
// The Mac's end of drivers/coral_usb.h. Build:
//   clang -O2 -framework IOKit -framework CoreFoundation -framework CoreGraphics -framework ImageIO tools/phone_usb.c -o phone-usb
// phone-usb status | log | restart | record MS | frames | stacks PID | memory | modem N. Control requests only,
// no driver. record 25 notes why frames come 25 ms late, record 0 stops it.
// stacks 0 is for a start that hangs: the programs and where SpringBoard and
// backboardd wait. stacks PID adds another program to it. memory lists what
// the kernel itself holds, from 1 MiB up. modem N performs the first N steps of
// drivers/radio/mpss.c: 2 only reads the firmware, 10 has it answer, 21 scans.
// 101 to 105 repeat a scan with some of the channels, 111 and 112 join again with
// every speed or the old ones. 121 turns the satellite receiver on, 120 off.
// The screen, places in the pixels of its picture:
//   shot FILE.png            what the panel shows
//   photo FILE.png           the last picture of camera 6 (wide), 7 (tele) or 8 (front)
//   tap X Y [MS]             MS from 500 is a long press
//   swipe X Y X2 Y2 [MS]     lifts while it moves, so a page flies on
//   drag X Y X2 Y2 [MS]      rests before it lifts
//   key power|up|down        a short press of a button
// The last four wait until nobody has touched the screen for 5 s, half a minute at most.
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/usb/IOUSBLib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../drivers/coral_hands.h"
#include "../drivers/coral_usb.h"
#include "phone_picture.h"
#include "../drivers/coral_media.h"

static IOUSBDeviceInterface182 **find(void)
{
    CFMutableDictionaryRef match=IOServiceMatching("IOUSBHostDevice");
    int vendor=0x1209,product=1;
    CFNumberRef v=CFNumberCreate(NULL,kCFNumberIntType,&vendor),p=CFNumberCreate(NULL,kCFNumberIntType,&product);
    CFDictionarySetValue(match,CFSTR("idVendor"),v);
    CFDictionarySetValue(match,CFSTR("idProduct"),p);
    CFRelease(v);
    CFRelease(p);
    io_iterator_t all=0;
    IOUSBDeviceInterface182 **found=NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault,match,&all)) return NULL;
    for (io_service_t s;!found && (s=IOIteratorNext(all));IOObjectRelease(s)) {
        io_name_t name="";
        (void)IORegistryEntryGetName(s,name);
        if (strcmp(name,"Pixel 4 XL Coral")) continue;      // The identity is a shared one
        IOCFPlugInInterface **plug=NULL;
        SInt32 score;
        if (IOCreatePlugInInterfaceForService(s,kIOUSBDeviceUserClientTypeID,kIOCFPlugInInterfaceID,&plug,&score)) continue;
        (void)(*plug)->QueryInterface(plug,CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID182),(LPVOID *)&found);
        (*plug)->Release(plug);
    }
    IOObjectRelease(all);
    return found;
}

// The phone answers at once while it is configured, and looks at the cable every 10 ms while
// it is not. macOS configures a device only when a driver wants it, and ours has none: each
// request took 33 ms, and a picture 6 seconds. At the end it is left as it was, so that the
// phone can rest.
static IOUSBDeviceInterface182 **take(void)
{
    IOUSBDeviceInterface182 **d=find();
    if (!d) { fprintf(stderr,"The phone is not on USB. macOS may be asking to allow the accessory\n"); return NULL; }
    IOReturn e=(*d)->USBDeviceOpenSeize(d);
    if (e) {
        fprintf(stderr,"open: %#x\n",e);
        (*d)->Release(d);
        return NULL;
    }
    if ((*d)->SetConfiguration(d,1)) fprintf(stderr,"Not configured, so this will be slow\n");
    return d;
}
static void leave(IOUSBDeviceInterface182 **d,bool there)
{
    if (there) (void)(*d)->SetConfiguration(d,0);
    (void)(*d)->USBDeviceClose(d);
    (*d)->Release(d);
}

static int ask(IOUSBDeviceInterface182 **d,uint8_t type,uint8_t what,uint16_t value,uint16_t index,void *data,uint16_t room)
{
    IOUSBDevRequestTO r={.bmRequestType=type,.bRequest=what,.wValue=value,.wIndex=index,.wLength=room,.pData=data,
        .noDataTimeout=2000,.completionTimeout=2000};
    IOReturn e=(*d)->DeviceRequestTO(d,&r);
    if (e) fprintf(stderr,"request %u: %#x\n",what,e);
    return e ? -1 : (int)r.wLenDone;
}

static bool png(const char *file,const uint32_t *pixels,uint32_t wide,uint32_t high)
{
    CGColorSpaceRef space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c=CGBitmapContextCreate((void *)(uintptr_t)pixels,wide,high,8,wide*4,space,
        (CGBitmapInfo)kCGImageAlphaNoneSkipFirst|kCGBitmapByteOrder32Little);
    CGImageRef image=c ? CGBitmapContextCreateImage(c) : NULL;
    CFURLRef url=CFURLCreateFromFileSystemRepresentation(NULL,(const UInt8 *)file,(CFIndex)strlen(file),false);
    CGImageDestinationRef to=url ? CGImageDestinationCreateWithURL(url,CFSTR("public.png"),1,NULL) : NULL;
    bool ok=false;
    if (image && to) {
        CGImageDestinationAddImage(to,image,NULL);
        ok=CGImageDestinationFinalize(to);
    }
    if (to) CFRelease(to);
    if (url) CFRelease(url);
    if (image) CGImageRelease(image);
    if (c) CGContextRelease(c);
    CGColorSpaceRelease(space);
    return ok;
}
static int head(IOUSBDeviceInterface182 **d,struct coral_shot *s)
{
    int n=ask(d,0xc0,CORAL_USB_PICTURE,0,0,s,sizeof(*s));
    if (n==(int)sizeof(*s) && s->magic==HANDS_MAGIC && s->wide && s->high && s->wide<=4096 && s->high<=4096) return 0;
    fprintf(stderr,"This start of the phone does not show its screen\n");
    return -1;
}
static int shot(IOUSBDeviceInterface182 **d,const char *file,uint16_t what)
{
    struct coral_shot s;
    if (ask(d,0x40,CORAL_USB_SHOT,what,0,NULL,0)<0 || head(d,&s)) return -1;
    if (!s.bytes || s.bytes>hands_room(s.wide,s.high)) return -1;
    uint8_t *packed=malloc(s.bytes);
    uint32_t *pixels=malloc((size_t)s.wide*s.high*4);
    uint32_t have=0;
    while (packed && have<s.bytes) {
        uint32_t at=HANDS_HEAD+have,most=s.bytes-have<USB_LOG_MOST ? s.bytes-have : USB_LOG_MOST;
        int n=ask(d,0xc0,CORAL_USB_PICTURE,(uint16_t)at,(uint16_t)(at>>16),packed+have,(uint16_t)most);
        if (n<=0) break;
        have+=(uint32_t)n;
    }
    bool ok=packed && pixels && have==s.bytes && picture_unpack(packed,have,pixels,s.wide,s.high) && png(file,pixels,s.wide,s.high);
    if (ok) {
        printf("%u x %u, %u bytes, light %u%s\n",s.wide,s.high,s.bytes,s.light,s.flags&HANDS_TORN ? ", moved while it was taken" : "");
        if (s.quiet<HANDS_NEVER) printf("a person touched it %u s ago\n",s.quiet/1000);
    } else fprintf(stderr,"No whole picture: %u of %u bytes\n",have,s.bytes);
    free(packed);
    free(pixels);
    return ok ? 0 : -1;
}
// The person at the phone goes first.
static int turn(IOUSBDeviceInterface182 **d,struct coral_shot *s)
{
    for (unsigned waited=0;;waited++) {
        if (head(d,s)) return -1;
        if (s->quiet>=HANDS_PERSON_MS) return 0;
        if (!waited) fprintf(stderr,"Someone is using the phone. Waiting\n");
        if (waited==30) { fprintf(stderr,"Still in use. Nothing was touched\n"); return -1; }
        sleep(1);
    }
}
static int gesture(IOUSBDeviceInterface182 **d,int count,char **at)
{
    struct coral_shot s;
    bool tap=!strcmp(at[0],"tap"),drag=!strcmp(at[0],"drag");
    int places=tap ? 2 : 4;
    if (turn(d,&s)) return -1;
    uint16_t p[4];
    for (int i=0;i<4;i++) {
        long v=strtol(at[1+(i<places ? i : i-2)],NULL,10),most=(long)(i%2 ? s.high : s.wide)-1;
        if (v<0 || v>most) { fprintf(stderr,"The screen has %u x %u\n",s.wide,s.high); return -1; }
        p[i]=(uint16_t)((v*65535+most/2)/most);
    }
    long ms=count>places+1 ? strtol(at[places+1],NULL,10) : tap ? 60 : drag ? 400 : 200;
    long hold=tap ? ms : drag ? 150 : 0;
    if (tap) ms=0;
    if (ms<0 || hold<0 || ms+hold<20 || ms+hold>HANDS_LONGEST) { fprintf(stderr,"20 to %d ms\n",HANDS_LONGEST); return -1; }
    if (ask(d,0x40,CORAL_USB_FROM,p[0],p[1],NULL,0)<0 || ask(d,0x40,CORAL_USB_TO,p[2],p[3],NULL,0)<0 ||
        ask(d,0x40,CORAL_USB_GESTURE,(uint16_t)ms,(uint16_t)hold,NULL,0)<0) return -1;
    usleep((useconds_t)(ms+hold+40)*1000);
    return 0;
}
// phone-usb audio N | sound N | camera N | chips N | port N | video N ask for a part of the
// sound or the cameras, where it is built in. phone-usb log shows what came of it.
// audio N starts the audio DSP as far as step N of drivers/coral_audio.c: 1 reads,
// 7 starts it, 11 leaves it on, 0 turns it off. sound N with that DSP on: 1 clocks,
// 2 a tone nobody hears, 3 a tone of three seconds, 4 what iOS plays (by itself after a
// start), 0 stops it. 6 keeps the amplifiers off for this run, 5 allows them again.
// loud N: iOS at its loudest is N dB under Android's level, 16 at first and 6 at the most.
// camera 1 looks for the cameras' regulator, 2 to 4 read one camera's id, 5 all.
// chips 1 reads the amplifiers' ids, 2 the microphones' chip. port N writes down
// for N seconds what is in the USB-C port. video 1 starts the video hardware and has
// it decode one test picture, 2 leaves it on, 0 turns it off.
// cache N, in any build with one of these: the processors' part of the cache before the RAM,
// 1 on (so it starts), 0 off, 2 only looks. The log says how long a line takes with it.
static int ask_media(int value)
{
    IOUSBDeviceInterface182 **d=take();
    if (!d) return 1;
    int n=ask(d,0x40,CORAL_USB_MEDIA,(uint16_t)value,0,NULL,0);
    if (n<0) fprintf(stderr,"Refused: not in this build, or the last one still runs\n");
    leave(d,true);
    return n<0;
}

int main(int argc,char **argv)
{
    int part=argc==3 ? coral_media_value(argv[1],atoi(argv[2])) : -1;
    if (part>=0) return ask_media(part);
    static char data[USB_LOG_MOST];
    const char *what=argc>=2 ? argv[1] : "";
    bool record=argc==3 && !strcmp(what,"record"),modem=argc==3 && !strcmp(what,"modem");
    bool memory=argc==2 && !strcmp(what,"memory"),stacks=memory || (argc==3 && !strcmp(what,"stacks"));
    bool look=argc==3 && (!strcmp(what,"shot") || !strcmp(what,"photo")),key=argc==3 && !strcmp(what,"key");
    bool hand=((argc==4 || argc==5) && !strcmp(what,"tap")) || ((argc==6 || argc==7) && (!strcmp(what,"swipe") || !strcmp(what,"drag")));
    unsigned button=!key ? 0 : !strcmp(argv[2],"power") ? 1 : !strcmp(argv[2],"up") ? 2 : !strcmp(argv[2],"down") ? 3 : 0;
    if ((key && !button) || (!record && !stacks && !modem && !look && !key && !hand && (argc!=2 || (strcmp(what,"status") && strcmp(what,"log") && strcmp(what,"restart") && strcmp(what,"fastboot") && strcmp(what,"frames"))))) {
        fprintf(stderr,"Usage: phone-usb status|log|restart|fastboot|frames|record MS|stacks PID|memory|modem N|shot FILE.png|photo FILE.png|"
            "tap X Y [MS]|swipe X Y X2 Y2 [MS]|drag X Y X2 Y2 [MS]|key power|up|down\n");
        return 2;
    }
    IOUSBDeviceInterface182 **d=take();
    if (!d) return 1;
    bool stays=strcmp(what,"restart") && strcmp(what,"fastboot");
    int n=-1;
    if (!strcmp(what,"status")) {
        n=ask(d,0xc0,CORAL_USB_TEXT,0,0,data,512);
        if (n>0) fwrite(data,1,(size_t)n,stdout);
    } else if (!strcmp(what,"log")) {
        for (uint32_t at=0;(n=ask(d,0xc0,CORAL_USB_LOG,(uint16_t)at,(uint16_t)(at>>16),data,sizeof(data)))>0;at+=(uint32_t)n)
            fwrite(data,1,(size_t)n,stdout);
    } else if (!strcmp(what,"frames") || stacks) {
        if (stacks) {
            if (ask(d,0x40,CORAL_USB_STACKS,memory ? 65535 : (uint16_t)atoi(argv[2]),0,NULL,0)<0) fprintf(stderr,"The phone refused\n");
            sleep(2);
        }
        n=ask(d,0xc0,CORAL_USB_FRAMES,0,0,data,512);
        if (n>0) fwrite(data,1,(size_t)n,stdout);
        for (uint32_t at=1;n>0 && (n=ask(d,0xc0,CORAL_USB_FRAMES,(uint16_t)at,(uint16_t)(at>>16),data,sizeof(data)))>0;at+=(uint32_t)n)
            fwrite(data,1,(size_t)n,stdout);
    } else if (look) {
        n=shot(d,argv[2],!strcmp(what,"photo"));
    } else if (hand) {
        n=gesture(d,argc-1,argv+1);
    } else if (key) {
        struct coral_shot s;
        n=turn(d,&s) ? -1 : ask(d,0x40,CORAL_USB_KEY,(uint16_t)button,0,NULL,0);
    } else if (modem) {
        n=ask(d,0x40,CORAL_USB_MODEM,(uint16_t)atoi(argv[2]),0,NULL,0);
    } else if (record) {
        n=ask(d,0x40,CORAL_USB_RECORD,(uint16_t)atoi(argv[2]),0,NULL,0);
    } else {
        // fastboot: the bootloader is asked to stay, for the next image. Nothing is flashed.
        bool stay=!strcmp(what,"fastboot");
        n=ask(d,0x40,CORAL_USB_RESTART,CORAL_USB_WORD1,stay ? CORAL_USB_WORD3 : CORAL_USB_WORD2,NULL,0);
        if (!n) puts(stay ? "Restarting into fastboot" : "Restarting. Android follows in about half a minute");
    }
    leave(d,stays);
    return n<0;
}
