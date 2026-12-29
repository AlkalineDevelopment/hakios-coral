// SPDX-License-Identifier: MIT
// Inserted into configd alone. configd gives every network interface a service with
// DHCP, IPv6 and the rest, but only for those there early in the boot. This phone's
// Wi-Fi comes later: it joined, 318 frames arrived and none was ever sent, since
// nobody asked for an address (run 165). Do for en0 what configd does for the
// others, with its own function, and only if en0 has no service yet. It is kept in
// the network settings on the disk, so once is enough.
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <net/if.h>
#include <pthread.h>
#include <stdlib.h>
#include <unistd.h>
#include "motion_note.h"

#define NET_LIBRARY "/System/Library/Frameworks/SystemConfiguration.framework/SystemConfiguration"
enum net_result { NET_ADDED, NET_THERE, NET_NO_LIBRARY, NET_NO_INTERFACE, NET_NOT_RADIO, NET_NO_SETTINGS, NET_REFUSED };

// The SDK keeps these from iOS programs. The library has them.
static struct {
    CFTypeRef (*open)(CFAllocatorRef,CFStringRef,CFStringRef);
    Boolean (*lock)(CFTypeRef,Boolean),(*unlock)(CFTypeRef),(*commit)(CFTypeRef),(*apply)(CFTypeRef);
    CFArrayRef (*interfaces)(void),(*services)(CFTypeRef);
    CFStringRef (*name)(CFTypeRef),(*type)(CFTypeRef);
    CFTypeRef (*current)(CFTypeRef),(*create)(CFTypeRef),(*of)(CFTypeRef);
    Boolean (*use)(CFTypeRef),(*establish)(CFTypeRef,CFTypeRef);
    int (*error)(void);
} net;

static bool net_load(void)
{
    void *l=dlopen(NET_LIBRARY,RTLD_LAZY);
    if (!l) return false;
    const struct { void **to; const char *name; } all[]={
        {(void **)&net.open,"SCPreferencesCreate"},{(void **)&net.lock,"SCPreferencesLock"},
        {(void **)&net.unlock,"SCPreferencesUnlock"},{(void **)&net.commit,"SCPreferencesCommitChanges"},
        {(void **)&net.apply,"SCPreferencesApplyChanges"},{(void **)&net.interfaces,"SCNetworkInterfaceCopyAll"},
        {(void **)&net.services,"SCNetworkSetCopyServices"},{(void **)&net.name,"SCNetworkInterfaceGetBSDName"},
        {(void **)&net.type,"SCNetworkInterfaceGetInterfaceType"},{(void **)&net.current,"SCNetworkSetCopyCurrent"},
        {(void **)&net.create,"SCNetworkSetCreate"},{(void **)&net.of,"SCNetworkServiceGetInterface"},
        {(void **)&net.use,"SCNetworkSetSetCurrent"},{(void **)&net.establish,"SCNetworkSetEstablishDefaultInterfaceConfiguration"},
        {(void **)&net.error,"SCError"}
    };
    for (unsigned i=0;i<sizeof(all)/sizeof(*all);i++) if (!(*all[i].to=dlsym(l,all[i].name))) return false;
    return true;
}

static bool net_has_service(CFTypeRef set,CFStringRef bsd)
{
    bool found=false;
    CFArrayRef all=net.services(set);
    for (CFIndex i=0;all && i<CFArrayGetCount(all);i++) {
        CFTypeRef face=net.of(CFArrayGetValueAtIndex(all,i));
        CFStringRef name=face ? net.name(face) : NULL;
        if (name && CFEqual(name,bsd)) found=true;
    }
    if (all) CFRelease(all);
    return found;
}

// `file` is NULL for the system's own settings.
static enum net_result net_add(CFStringRef bsd,CFStringRef file)
{
    if (!net.error && !net_load()) return NET_NO_LIBRARY;
    CFArrayRef all=net.interfaces();
    CFTypeRef face=NULL;
    for (CFIndex i=0;all && i<CFArrayGetCount(all) && !face;i++) {
        CFTypeRef one=CFArrayGetValueAtIndex(all,i);
        CFStringRef name=net.name(one);
        if (name && CFEqual(name,bsd)) face=one;
    }
    enum net_result r=NET_NO_INTERFACE;
    CFTypeRef settings=NULL,set=NULL;
    bool locked=false;
    if (!face) goto out;
    CFStringRef type=net.type(face);
    r=NET_NOT_RADIO;
    if (!type || !CFEqual(type,CFSTR("IEEE80211"))) goto out;
    r=NET_NO_SETTINGS;
    if (!(settings=net.open(NULL,CFSTR("coral-network"),file)) || !(locked=net.lock(settings,true))) goto out;
    r=NET_REFUSED;
    if (!(set=net.current(settings)) && (!(set=net.create(settings)) || !net.use(set))) goto out;
    r=NET_THERE;
    if (net_has_service(set,bsd)) goto out;
    r=net.establish(set,face) && net_has_service(set,bsd) && net.commit(settings) && (file || net.apply(settings)) ?
        NET_ADDED : NET_REFUSED;
 out:
    if (locked) net.unlock(settings);
    if (set) CFRelease(set);
    if (settings) CFRelease(settings);
    if (all) CFRelease(all);
    return r;
}

#ifndef CORAL_NETWORK_TEST
static void *net_wait(void *arg)
{
    (void)arg;
    static const char *const said[]={"a service for en0 added","en0 has its service","no SystemConfiguration","en0 is not listed",
                                     "en0 is no radio","no settings","refused"};
    while (!if_nametoindex("en0")) sleep(2);
    enum net_result r=NET_NO_INTERFACE;
    // Its entry in the registry follows the interface.
    for (unsigned i=0;i<30 && r==NET_NO_INTERFACE;i++) { sleep(1); r=net_add(CFSTR("en0"),NULL); }
    if (motion_wanted()) motion_note("network: %s (%d)",said[r],r>NET_THERE && net.error ? net.error() : 0);
    return NULL;
}

__attribute__((constructor)) static void coral_network_start(void)
{
    if (strcmp(getprogname(),"configd")) return;
    pthread_t t;
    if (!pthread_create(&t,NULL,net_wait,NULL)) (void)pthread_detach(t);
}
#endif
