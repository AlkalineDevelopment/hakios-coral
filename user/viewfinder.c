// SPDX-License-Identifier: MIT
// Beside HakiOS's preview fix in the Camera app. The app has buttons for 1x and 2x on
// an iPhone with one rear lens of 48 megapixels, whose middle is its 2x. This phone has
// a second lens for that, joined to the first in cameracaptured (user/camera.patch).
// For the app it is the same: one rear camera with something real at 2x.
#include <CoreFoundation/CoreFoundation.h>
#include <objc/runtime.h>
#include <string.h>
#include "motion_note.h"

enum { BACK_WIDE=2 };           // CAMCaptureDevice: the one rear camera by itself
typedef CFArrayRef (*factors_fn)(id,SEL,long mode,long device);
static factors_fn theirs;

static CFArrayRef factors(id self,SEL sel,long mode,long device)
{
    static CFArrayRef both;
    CFArrayRef list=theirs(self,sel,mode,device);
    double first=0;
    if (device!=BACK_WIDE || !list || CFArrayGetCount(list)!=1 ||
        !CFNumberGetValue(CFArrayGetValueAtIndex(list,0),kCFNumberDoubleType,&first) || first!=1) return list;
    if (!both) {
        const double steps[2]={1,2};
        const void *numbers[2]={CFNumberCreate(NULL,kCFNumberDoubleType,&steps[0]),CFNumberCreate(NULL,kCFNumberDoubleType,&steps[1])};
        CFArrayRef made=CFArrayCreate(NULL,numbers,2,&kCFTypeArrayCallBacks);
        CFRelease(numbers[0]);
        CFRelease(numbers[1]);
        both=made;              // Kept for good, one more if two threads meet here
    }
    return both ? both : list;
}
__attribute__((constructor)) static void coral_viewfinder_start(void)
{
    Class c=objc_getClass("CAMCaptureCapabilities");
    Method m=c ? class_getInstanceMethod(c,sel_registerName("significantZoomFactorsForMode:device:")) : NULL;
    const char *types=m ? method_getTypeEncoding(m) : NULL;
    bool ok=motion_wanted() && types && !strcmp(types,"@32@0:8q16q24");
    if (ok) theirs=(factors_fn)method_setImplementation(m,(IMP)factors);
    motion_note("camera: zoom buttons %s",ok ? "1x and 2x" : "as they are");
}
