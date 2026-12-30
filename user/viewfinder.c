// SPDX-License-Identifier: MIT
// Beside HakiOS's preview fix in the Camera app. The app has buttons for 1x and 2x on
// an iPhone with one rear lens of 48 megapixels, whose middle is its 2x. This phone has
// a second lens for that, joined to the first in cameracaptured (user/camera.patch).
// For the app it is the same: one rear camera with something real at 2x.
#include <CoreFoundation/CoreFoundation.h>
#include <objc/runtime.h>
#include <string.h>
#include "hear.h"
#if CORAL_CAMERA_LOG
#include "crash.h"
#include "lines.h"
#endif
#include <objc/message.h>

enum { BACK=0, BACK_WIDE=2 };   // CAMCaptureDevice: whichever rear camera fits, and the one there is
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
    if ((device!=BACK && device!=BACK_WIDE) || !list || CFArrayGetCount(list)!=1 ||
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
// An iPhone 11 films in 4K and with 60, 120 and 240 pictures a second. This phone's cameras are read
// 30 times a second, at most 1080 lines go into a film, and asked for more the whole camera stops.
// Until they can, the app does not offer it. Its switches for these are plain booleans.
static void without(id has)
{
    static const char *const kinds[]={"4k","4K","60","120","240","lomo"};
    unsigned count=0,off=0;
    char names[200]="";
    Ivar *all=class_copyIvarList(object_getClass(has),&count);
    for (unsigned i=0;all && i<count;i++) {
        const char *name=ivar_getName(all[i]),*type=ivar_getTypeEncoding(all[i]);
        if (!name || !type || (strcmp(type,"B") && strcmp(type,"c"))) continue;
        bool one=false;
        for (unsigned k=0;k<sizeof(kinds)/sizeof(kinds[0]);k++) one|=strstr(name,kinds[k])!=NULL;
        uint8_t *is=(uint8_t *)has+ivar_getOffset(all[i]);
        if (!one || !*is) continue;
        *is=0;
        off++;
        if (strlen(names)+strlen(name)+2<sizeof(names)) { strcat(names," "); strcat(names,name); }
    }
    free(all);
    motion_note("camera: not offered, %u:%s",off,names);
}
// MobileGestalt says truly that there is no ultra-wide lens (loader/adt.c). The app then
// takes one from its list of an iPhone 11's cameras after all, starts at its 2x and
// arranges everything for two lenses. Put right as soon as the list is made.
typedef id (*made_fn)(id,SEL,long host);
static made_fn made_by_them;
static id made(id self,SEL sel,long host)
{
    id has=made_by_them(self,sel,host);
    static const char *const absent[]={"_backSuperWideSupported","_backWideDualSupported"};
    for (unsigned i=0;has && i<2;i++) {
        Ivar v=class_getInstanceVariable(object_getClass(has),absent[i]);
        if (v) *((uint8_t *)has+ivar_getOffset(v))=0;
    }
    if (has) without(has);
    // And it is one of those with a 2x that is no mere enlargement. The app then has both steps
    // on its zoom button and everything between them on its dial.
    Ivar two=has ? class_getInstanceVariable(object_getClass(has),"_backQuadraWideSupported") : NULL;
    if (two) *((uint8_t *)has+ivar_getOffset(two))=1;
    static const char *const times[]={"_quadraWideRelativeZoomFactor","_quadraWideDisplayZoomFactor"};
    for (unsigned i=0;two && i<2;i++) {
        Ivar v=class_getInstanceVariable(object_getClass(has),times[i]);
        const char *kind=v ? ivar_getTypeEncoding(v) : NULL;
        if (!kind || strcmp(kind,"d")) continue;
        double *factor=(double *)((uint8_t *)has+ivar_getOffset(v));
        if (!(*factor>1)) *factor=2;
    }
    return has;
}
// HEVC in software takes five seconds for a photograph and is far too slow for a film. Until the
// phone's own encoder has a driver the app is told what is so, and uses JPEG and H.264, as it
// does on an iPhone without one.
static BOOL no_hevc(__unused id self,__unused SEL sel) { return 0; }
__attribute__((constructor)) static void coral_viewfinder_start(void)
{
    Class c=objc_getClass("CAMCaptureCapabilities");
    Method m=c ? class_getInstanceMethod(c,sel_registerName("significantZoomFactorsForMode:device:")) : NULL;
    const char *types=m ? method_getTypeEncoding(m) : NULL;
#if CORAL_CAMERA_LOG
    if (motion_wanted()) {
        lines_to_notes();
        crash_watch();
        hear(HEAR_ALL);
    }
#endif
    bool ok=motion_wanted() && types && !strcmp(types,"@32@0:8q16q24");
    if (ok) theirs=(factors_fn)method_setImplementation(m,(IMP)factors);
    Method n=c ? class_getInstanceMethod(c,sel_registerName("initWithHostProcess:")) : NULL;
    types=n ? method_getTypeEncoding(n) : NULL;
    bool one=ok && types && !strcmp(types,"@24@0:8q16") && class_getInstanceVariable(c,"_backSuperWideSupported") &&
             class_getInstanceVariable(c,"_backWideDualSupported");
    if (one) made_by_them=(made_fn)method_setImplementation(n,(IMP)made);
    const bool two=one && class_getInstanceVariable(c,"_backQuadraWideSupported");
    Method h=c ? class_getInstanceMethod(c,sel_registerName("isHEVCEncodingSupported")) : NULL;
    types=h ? method_getTypeEncoding(h) : NULL;
    const bool plain=one && types && !strcmp(types,"B16@0:8");
    if (plain) (void)method_setImplementation(h,(IMP)no_hevc);
    motion_note("camera: %s, zoom buttons %s, %s",plain ? "JPEG and H.264" : "HEVC AS IT IS",two ? "1x and 2x" : "NOT THERE",one ? "no ultra-wide lens" : "THE ULTRA-WIDE LENS STAYS");
}
