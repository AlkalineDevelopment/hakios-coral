// SPDX-License-Identifier: MIT
// The Mac's end of drivers/coral_usb.h. Build:
//   clang -O2 -framework IOKit -framework CoreFoundation tools/phone_usb.c -o phone-usb
// phone-usb status | log | restart | record MS | frames | stacks PID | memory | modem N. Control requests only,
// no driver. record 25 notes why frames come 25 ms late, record 0 stops it.
// stacks 0 is for a start that hangs: the programs and where SpringBoard and
// backboardd wait. stacks PID adds another program to it. memory lists what
// the kernel itself holds, from 1 MiB up. modem N performs the first N steps of
// drivers/radio/mpss.c: 2 only reads the firmware, 10 has it answer, 21 scans.
// 101 to 105 repeat a scan with some of the channels, 111 and 112 join again with
// every speed or the old ones. 121 turns the satellite receiver on, 120 off.
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/usb/IOUSBLib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../drivers/coral_usb.h"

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

static int ask(IOUSBDeviceInterface182 **d,uint8_t type,uint8_t what,uint16_t value,uint16_t index,void *data,uint16_t room)
{
    IOUSBDevRequestTO r={.bmRequestType=type,.bRequest=what,.wValue=value,.wIndex=index,.wLength=room,.pData=data,
        .noDataTimeout=2000,.completionTimeout=2000};
    IOReturn e=(*d)->DeviceRequestTO(d,&r);
    if (e) fprintf(stderr,"request %u: %#x\n",what,e);
    return e ? -1 : (int)r.wLenDone;
}

int main(int argc,char **argv)
{
    static char data[USB_LOG_MOST];
    const char *what=argc>=2 ? argv[1] : "";
    bool record=argc==3 && !strcmp(what,"record"),modem=argc==3 && !strcmp(what,"modem");
    bool memory=argc==2 && !strcmp(what,"memory"),stacks=memory || (argc==3 && !strcmp(what,"stacks"));
    if (!record && !stacks && !modem && (argc!=2 || (strcmp(what,"status") && strcmp(what,"log") && strcmp(what,"restart") && strcmp(what,"frames")))) {
        fprintf(stderr,"Usage: phone-usb status|log|restart|frames|record MS|stacks PID|memory|modem N\n");
        return 2;
    }
    IOUSBDeviceInterface182 **d=find();
    if (!d) { fprintf(stderr,"The phone is not on USB. macOS may be asking to allow the accessory\n"); return 1; }
    IOReturn e=(*d)->USBDeviceOpenSeize(d);
    if (e) { fprintf(stderr,"open: %#x\n",e); return 1; }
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
    } else if (modem) {
        n=ask(d,0x40,CORAL_USB_MODEM,(uint16_t)atoi(argv[2]),0,NULL,0);
    } else if (record) {
        n=ask(d,0x40,CORAL_USB_RECORD,(uint16_t)atoi(argv[2]),0,NULL,0);
    } else {
        n=ask(d,0x40,CORAL_USB_RESTART,CORAL_USB_WORD1,CORAL_USB_WORD2,NULL,0);
        if (!n) puts("Restarting. Android follows in about half a minute");
    }
    (void)(*d)->USBDeviceClose(d);
    (*d)->Release(d);
    return n<0;
}
