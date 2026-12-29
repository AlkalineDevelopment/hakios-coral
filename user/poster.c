// SPDX-License-Identifier: APSL-2.0
// Inserted into PosterBoard alone. A new device gets the Mercury poster on
// all but two product types. Metal draws it, so here it is black. Give it
// what those two get: the WallpaperKit collections poster with the default
// wallpaper, which the first stage makes Stripe. CoreAnimation draws that.
// Adapted from HakiOS inject_poster.c, 2026-12-28, see NOTICE.md. Counters
// replace its log, and the longer timeouts for an emulator are left out.
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <objc/message.h>
#include "hook.h"

#define MERCURY CFSTR("com.apple.MercuryPoster")
#define COLLECTIONS CFSTR("com.apple.WallpaperKit.CollectionsPoster")

typedef id (*initial_fn)(id,SEL,id,id);
typedef id (*incoming_fn)(id,SEL,id,id,id);
typedef id (*coordinator_fn)(id,SEL,id,id *);
typedef id (*descriptor_fn)(id,SEL,id);
typedef id (*create_fn)(id,SEL,id,id,id *);
static initial_fn original_initial;
static incoming_fn original_incoming;
static coordinator_fn original_coordinator;
static descriptor_fn original_static,original_dynamic;
static create_fn original_create;

static bool setting_up;    // inside the initial configurations method
static bool replacing;     // Mercury was asked for, its descriptor is next
static id mercury_descriptor,default_wallpaper;

static bool equal(id object,CFTypeRef value)
{
    return object && value && CFEqual((CFTypeRef)object,value);
}

// An unknown selector would end PosterBoard. Ask first.
static id send(id receiver,const char *name)
{
    SEL sel=sel_registerName(name);
    if (!receiver || !class_respondsToSelector(object_getClass(receiver),sel)) return NULL;
    return ((id (*)(id,SEL))objc_msgSend)(receiver,sel);
}

static id initial(id self,SEL selector,id provider,id role)
{
    setting_up=true;
    id result=original_initial(self,selector,provider,role);
    setting_up=replacing=false;
    return result;
}

static id coordinator(id self,SEL selector,id extension,id *error)
{
    if (setting_up && equal(extension,MERCURY)) {
        id bridge=send((id)objc_getClass("PBFWallpaperKitBridge"),"defaultBridge");
        id wallpaper=send(bridge,"defaultWallpaperIdentifier");
        if (wallpaper) {
            if (!default_wallpaper) default_wallpaper=(id)CFRetain((CFTypeRef)wallpaper);
            replacing=true;
            extension=(id)COLLECTIONS;
            coral_display_notify(CORAL_PB_REPLACED);
        }
    }
    return original_coordinator(self,selector,extension,error);
}

// Mercury's own identifier is the first one after its coordinator.
static id replaced(id descriptor)
{
    if (!replacing || !descriptor || equal(descriptor,(CFTypeRef)default_wallpaper)) return descriptor;
    if (!mercury_descriptor) mercury_descriptor=(id)CFRetain((CFTypeRef)descriptor);
    return equal(descriptor,(CFTypeRef)mercury_descriptor) ? default_wallpaper : descriptor;
}

static id static_descriptor(id self,SEL selector,id descriptor)
{
    return original_static(self,selector,replaced(descriptor));
}
static id dynamic_descriptor(id self,SEL selector,id descriptor)
{
    return original_dynamic(self,selector,replaced(descriptor));
}
static id create_descriptor(id self,SEL selector,id descriptor,id role,id *error)
{
    return original_create(self,selector,replaced(descriptor),role,error);
}

// The configuration also records which wallpaper it represents.
static id incoming(id self,SEL selector,id role,id template,id info)
{
    CFStringRef *key=(CFStringRef *)dlsym(RTLD_DEFAULT,"PBFWallpaperKitBridgeWallpaperRepresentingIdentifierUserInfoKey");
    if (mercury_descriptor && key && *key && info && CFGetTypeID((CFTypeRef)info)==CFDictionaryGetTypeID() &&
        equal((id)CFDictionaryGetValue((CFDictionaryRef)info,*key),(CFTypeRef)mercury_descriptor)) {
        CFMutableDictionaryRef changed=CFDictionaryCreateMutableCopy(NULL,0,(CFDictionaryRef)info);
        CFDictionarySetValue(changed,*key,(CFTypeRef)default_wallpaper);
        id result=original_incoming(self,selector,role,template,(id)changed);
        CFRelease(changed);
        return result;
    }
    return original_incoming(self,selector,role,template,info);
}

// Compare the encoding without offsets and qualifiers, simple types only.
static bool encoded(Method m,const char *types)
{
    const char *t=m ? method_getTypeEncoding(m) : NULL;
    if (!t) return false;
    for (;*t;t++) {
        if ((*t>='0' && *t<='9') || strchr("rnNoORV",*t)) continue;
        if (*t!=*types++) return false;
    }
    return !*types;
}

__attribute__((constructor)) static void coral_poster_start(void)
{
    // The hero poster stays only if this program may use the GPU. By default
    // the image lists backboardd alone: half of Mercury's shaders do not
    // compile for the Adreno 640 yet. Stripe needs no shader of its own.
    if (strcmp(getprogname(),"PosterBoard") || coral_metal_for("PosterBoard")) return;
    static const char helper[]="PBFInitialPosterHelper",store[]="PBFPosterExtensionDataStore",
        extension[]="PBFPosterExtensionStoreCoordinator";
    const struct { const char *owner; bool of_class; const char *name,*types; IMP code; void *original; } hooks[]={
        {helper,true,"initialPosterConfigurationsWithModelCoordinatorProvider:role:","@@:@@",
         (IMP)initial,&original_initial},
        {helper,true,"incomingPosterConfigurationForRole:templatePath:userInfo:","@@:@@@",
         (IMP)incoming,&original_incoming},
        {store,false,"pbf_posterExtensionStoreCoordinatorForProviderIdentifier:error:","@@:@^@",
         (IMP)coordinator,&original_coordinator},
        {extension,false,"staticDescriptorStoreCoordinatorForIdentifier:","@@:@",
         (IMP)static_descriptor,&original_static},
        {extension,false,"dynamicDescriptorStoreCoordinatorForIdentifier:","@@:@",
         (IMP)dynamic_descriptor,&original_dynamic},
        {extension,false,"createDynamicDescriptorStoreCoordinatorForIdentifier:role:error:","@@:@@^@",
         (IMP)create_descriptor,&original_create}
    };
    enum { HOOKS=sizeof(hooks)/sizeof(hooks[0]) };
    Method found[HOOKS];
    for (unsigned i=0;i<HOOKS;i++) {
        found[i]=coral_method(hooks[i].owner,hooks[i].of_class,hooks[i].name);
        if (!encoded(found[i],hooks[i].types)) {
            coral_display_notify(CORAL_PB_REJECTED);
            return;
        }
    }
    // Keep every original before its replacement can be called.
    for (unsigned i=0;i<HOOKS;i++) {
        IMP code=method_getImplementation(found[i]);
        memcpy(hooks[i].original,&code,sizeof(code));
        method_setImplementation(found[i],hooks[i].code);
    }
    coral_display_notify(CORAL_PB_INSTALLED);
}
