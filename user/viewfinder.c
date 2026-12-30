// SPDX-License-Identifier: MIT
// Beside HakiOS's preview fix in the Camera app. The app has buttons for 1x and 2x on
// an iPhone with one rear lens of 48 megapixels, whose middle is its 2x. This phone has
// a second lens for that, joined to the first in cameracaptured (user/camera.patch).
// For the app it is the same: one rear camera with something real at 2x.
#include <CoreFoundation/CoreFoundation.h>
#include <objc/runtime.h>
#include <string.h>
#include "hear.h"
#include <objc/message.h>

enum { BACK_WIDE=2 };           // CAMCaptureDevice: the one rear camera by itself
typedef CFArrayRef (*factors_fn)(id,SEL,long mode,long device);
static factors_fn theirs;

// What the app takes this phone for.
static void what_it_has(id self)
{
    static const char *const names[]={"isBackSuperWideSupported","isBackTelephotoSupported","isBackDualSupported","isBackWideDualSupported",
        "isBackTripleCameraSupported","isBackQuadraWideSupported"};
    static bool said;
    char line[200]="";
    if (__atomic_exchange_n(&said,true,__ATOMIC_RELAXED)) return;
    for (unsigned i=0;i<sizeof(names)/sizeof(names[0]);i++) {
        SEL s=sel_registerName(names[i]);
        bool has=class_respondsToSelector(object_getClass(self),s) && ((BOOL (*)(id,SEL))objc_msgSend)(self,s);
        snprintf(line+strlen(line),sizeof(line)-strlen(line)," %s %s",names[i]+6,has ? "yes," : "no,");
    }
    motion_note("camera: the app sees:%s",line);
}
static CFArrayRef factors(id self,SEL sel,long mode,long device)
{
    static CFArrayRef both;
    CFArrayRef list=theirs(self,sel,mode,device);
    static unsigned told;
    what_it_has(self);
    if (told<12) { told++; motion_note("camera: buttons for mode %ld, camera %ld: %ld",mode,device,list ? (long)CFArrayGetCount(list) : -1); }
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
#if CORAL_CAMERA_LOG
    if (motion_wanted()) hear(HEAR_ALL);
#endif
    bool ok=motion_wanted() && types && !strcmp(types,"@32@0:8q16q24");
    if (ok) theirs=(factors_fn)method_setImplementation(m,(IMP)factors);
    motion_note("camera: zoom buttons %s",ok ? "1x and 2x" : "as they are");
}
