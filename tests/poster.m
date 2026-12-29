// SPDX-License-Identifier: MIT
// PosterBoard's first poster against local stand-ins that follow the calls
// described in user/poster.c. No iOS framework or device is used.
#import <Foundation/Foundation.h>
#include <assert.h>
#include "coral_display.h"

static unsigned observed[CORAL_DISPLAY_EVENTS];
void coral_display_notify(unsigned event)
{
    assert(event<CORAL_DISPLAY_EVENTS);
    ++observed[event];
}
static NSString *extension,*descriptor,*represented;
extern NSString *const PBFWallpaperKitBridgeWallpaperRepresentingIdentifierUserInfoKey;
__attribute__((visibility("default")))
NSString *const PBFWallpaperKitBridgeWallpaperRepresentingIdentifierUserInfoKey=@"representing";

@interface PBFWallpaperKitBridge : NSObject
@end
@implementation PBFWallpaperKitBridge
+ (id)defaultBridge { static id bridge; if (!bridge) bridge=[self new]; return bridge; }
#ifndef NO_DEFAULT
- (NSString *)defaultWallpaperIdentifier { return @"7370"; }
#endif
@end

#ifdef MISMATCH
typedef long Role;
#else
typedef NSString *Role;
#endif
@interface PBFPosterExtensionStoreCoordinator : NSObject
- (id)staticDescriptorStoreCoordinatorForIdentifier:(NSString *)name;
- (id)dynamicDescriptorStoreCoordinatorForIdentifier:(NSString *)name;
- (id)createDynamicDescriptorStoreCoordinatorForIdentifier:(NSString *)name role:(Role)role error:(NSError **)error;
@end
@implementation PBFPosterExtensionStoreCoordinator
- (id)staticDescriptorStoreCoordinatorForIdentifier:(NSString *)name { descriptor=name; return nil; }
- (id)dynamicDescriptorStoreCoordinatorForIdentifier:(NSString *)name { descriptor=name; return nil; }
- (id)createDynamicDescriptorStoreCoordinatorForIdentifier:(NSString *)name role:(Role)role error:(NSError **)error
{ (void)role; (void)error; descriptor=name; return self; }
@end

@interface PBFPosterExtensionDataStore : NSObject
- (id)pbf_posterExtensionStoreCoordinatorForProviderIdentifier:(NSString *)name error:(NSError **)error;
@end
@implementation PBFPosterExtensionDataStore
- (id)pbf_posterExtensionStoreCoordinatorForProviderIdentifier:(NSString *)name error:(NSError **)error
{
    (void)error;
    extension=name;
    return [[PBFPosterExtensionStoreCoordinator new] autorelease];
}
@end

@interface PBFInitialPosterHelper : NSObject
+ (id)initialPosterConfigurationsWithModelCoordinatorProvider:(id)provider role:(id)role;
+ (id)incomingPosterConfigurationForRole:(id)role templatePath:(id)path userInfo:(id)info;
@end
@implementation PBFInitialPosterHelper
+ (id)initialPosterConfigurationsWithModelCoordinatorProvider:(id)provider role:(id)role
{
    static NSString *const hero=@"com.apple.MercuryPoster",*const name=@"mercury-descriptor";
    PBFPosterExtensionStoreCoordinator *found=
        [provider pbf_posterExtensionStoreCoordinatorForProviderIdentifier:hero error:NULL];
    if (![found staticDescriptorStoreCoordinatorForIdentifier:name] &&
        ![found dynamicDescriptorStoreCoordinatorForIdentifier:name])
        found=[found createDynamicDescriptorStoreCoordinatorForIdentifier:name role:(Role)role error:NULL];
    assert(found);
    return [self incomingPosterConfigurationForRole:role templatePath:@"/template" userInfo:
        @{PBFWallpaperKitBridgeWallpaperRepresentingIdentifierUserInfoKey:name,@"other":@1}];
}
+ (id)incomingPosterConfigurationForRole:(id)role templatePath:(id)path userInfo:(id)info
{
    assert(role && [path isEqual:@"/template"] && [info[@"other"] isEqual:@1]);
    represented=[info[PBFWallpaperKitBridgeWallpaperRepresentingIdentifierUserInfoKey] retain];
    return info;
}
@end

#if defined(WITH_METAL) || defined(COMPOSITOR_ONLY)
static int metal=1;
#else
static int metal;
#endif
#ifdef WITH_METAL
static const char *arguments="cpus=8 metal_procs=PosterBoard";
#else
static const char *arguments="cpus=8 metal_procs=";
#endif
int coral_test_sysctl(const char *name,void *out,size_t *size,void *in,size_t n);
int coral_test_sysctl(const char *name,void *out,size_t *size,void *in,size_t n)
{
    // The kernel's answer, not a boot argument, says whether Metal is on.
    if (!strcmp(name,"kern.hakios.coral_metal")) {
        assert(!in && !n && *size==sizeof(int));
        if (metal<0) return -1;
        *(int *)out=metal;
        return 0;
    }
    assert(!strcmp(name,"kern.bootargs") && !in && !n);
    strcpy(out,arguments);
    *size=strlen(arguments)+1;
    return 0;
}
#define sysctlbyname coral_test_sysctl
#include "../user/poster.c"

int main(void)
{
    @autoreleasepool {
        PBFPosterExtensionDataStore *store=[[PBFPosterExtensionDataStore new] autorelease];
        for (unsigned i=0;i<2;i++)
            assert([PBFInitialPosterHelper initialPosterConfigurationsWithModelCoordinatorProvider:store role:@"lock"]);
#if defined(MISMATCH) || defined(WITH_METAL) || defined(NO_DEFAULT) || defined(OTHER_PROGRAM)
        assert([extension isEqual:@"com.apple.MercuryPoster"]);
        assert([descriptor isEqual:@"mercury-descriptor"] && [represented isEqual:descriptor]);
        assert(!observed[CORAL_PB_REPLACED]);
#ifdef NO_DEFAULT
        assert(observed[CORAL_PB_INSTALLED]==1);
#else
        assert(!observed[CORAL_PB_INSTALLED]);
#endif
#ifdef MISMATCH
        assert(observed[CORAL_PB_REJECTED]==1);
#else
        assert(!observed[CORAL_PB_REJECTED]);
#endif
#else
        assert([extension isEqual:@"com.apple.WallpaperKit.CollectionsPoster"]);
        assert([descriptor isEqual:@"7370"] && [represented isEqual:@"7370"]);
        assert(observed[CORAL_PB_INSTALLED]==1 && observed[CORAL_PB_REPLACED]==2 && !observed[CORAL_PB_REJECTED]);
        // A person may still choose Mercury later. Only setup is changed.
        [store pbf_posterExtensionStoreCoordinatorForProviderIdentifier:@"com.apple.MercuryPoster" error:NULL];
        assert([extension isEqual:@"com.apple.MercuryPoster"]);
#endif
        puts("PASS first poster");
    }
    return 0;
}
