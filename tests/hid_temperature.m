// SPDX-License-Identifier: MIT
// Optional macOS interoperability check. Serialize and decode in process.
// This test never opens an input service or sends an event to a device.
#import <Foundation/Foundation.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "../drivers/coral_hid_temp.h"

extern CFTypeRef IOHIDEventCreateWithData(CFAllocatorRef,CFDataRef);
extern CFDataRef IOHIDEventCreateData(CFAllocatorRef,CFTypeRef);

@interface NSObject (CoralTemperatureReading)
- (double)temperatureLevel;
@end

int main(void)
{
    @autoreleasepool {
        NSBundle *hid=[NSBundle bundleWithPath:@"/System/Library/PrivateFrameworks/HID.framework"];
        if (![hid load]) {
            fputs("Cannot load the Mac HID event decoder\n",stderr);
            return 1;
        }
        for (int hundredths=-4000;hundredths<=15000;hundredths++) {
            struct coral_temp_event e;
            assert(coral_temp_encode(&e,hundredths,0x1122334455667788ULL,1234,1235,10));
            CFDataRef input=CFDataCreate(NULL,(const UInt8 *)&e,sizeof(e));
            assert(input);
            CFTypeRef event=IOHIDEventCreateWithData(NULL,input);
            assert(event);
            CFDataRef output=IOHIDEventCreateData(NULL,event);
            assert(output && CFEqual(input,output));
            id decoded=(__bridge id)event;
            assert([decoded respondsToSelector:@selector(temperatureLevel)]);
            assert(fabs([decoded temperatureLevel]-hundredths/100.0)<1.0/65536);
            CFRelease(output);
            CFRelease(event);
            CFRelease(input);
        }
        puts("PASS 19001 temperatures from -40.00 through 150.00 C via the Mac HID decoder");
    }
}
