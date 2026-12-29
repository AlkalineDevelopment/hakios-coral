// SPDX-License-Identifier: MIT
// The Mac's own SystemConfiguration, on settings that stay in memory: only an
// administrator may lock and save them, so those three calls are played.
#define CORAL_NETWORK_TEST
#include <assert.h>
#include "../user/network.c"

static CFTypeRef settings;
static bool held,refuse_lock,refuse_commit;
static unsigned commits;
static CFTypeRef (*real_open)(CFAllocatorRef,CFStringRef,CFStringRef);
static CFTypeRef open_once(CFAllocatorRef a,CFStringRef who,CFStringRef file)
{
    if (!settings) settings=real_open(a,who,file);
    return settings ? CFRetain(settings) : NULL;
}
static Boolean lock(CFTypeRef p,Boolean wait) { assert(p==settings && wait && !held); if (refuse_lock) return false; held=true; return true; }
static Boolean unlock(CFTypeRef p) { assert(p==settings && held); held=false; return true; }
static Boolean commit(CFTypeRef p) { assert(p==settings && held); commits++; return !refuse_commit; }

int main(int argc,char **argv)
{
    assert(argc==2 && argv[1][0]=='/');
    CFStringRef file=CFStringCreateWithCString(NULL,argv[1],kCFStringEncodingUTF8);
    assert(net_load());
    real_open=net.open;
    net.open=open_once;
    net.lock=lock;
    net.unlock=unlock;
    net.commit=commit;
    assert(net_add(CFSTR("en99"),file)==NET_NO_INTERFACE && !settings);
    // Which interface is the radio, and one that is not?
    CFArrayRef all=net.interfaces();
    CFStringRef radio=NULL,other=NULL;
    for (CFIndex i=0;i<CFArrayGetCount(all);i++) {
        CFTypeRef one=CFArrayGetValueAtIndex(all,i);
        CFStringRef type=net.type(one),name=net.name(one);
        if (!type || !name) continue;
        if (CFEqual(type,CFSTR("IEEE80211"))) radio=name; else other=name;
    }
    if (other) assert(net_add(other,file)==NET_NOT_RADIO && !settings);
    if (!radio) { puts("network PASS, without a radio"); return 0; }
    refuse_lock=true;
    assert(net_add(radio,file)==NET_NO_SETTINGS && !commits && !held);
    refuse_lock=false;
    assert(net_add(radio,file)==NET_ADDED && commits==1 && !held);
    assert(net_add(radio,file)==NET_THERE && commits==1 && !held);     // Once is enough
    // One service came of it, for that interface.
    CFTypeRef set=net.current(settings);
    CFArrayRef services=net.services(set);
    assert(CFArrayGetCount(services)==1 && net_has_service(set,radio) && !net_has_service(set,CFSTR("en99")));
    // Settings that cannot be saved are no success.
    CFRelease(settings);
    settings=NULL;
    refuse_commit=true;
    assert(net_add(radio,file)==NET_REFUSED && commits==2 && !held);
    assert(access(argv[1],F_OK));                               // Nothing was written anywhere
    puts("network PASS");
}
