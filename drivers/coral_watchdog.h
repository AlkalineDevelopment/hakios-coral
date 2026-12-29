// SPDX-License-Identifier: APSL-2.0
// Coral startup, included once from GenericARMPE.cpp. The watchdogd
// service and selector contract follow the Cepheus port (see NOTICE.md).
#pragma once
#include <IOKit/IOKitKeys.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOUserClient.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <sys/systm.h>
#include "kconfig.h"
#include "coral_heartbeat.h"
#include "coral_ufs_profile.h"

extern "C" {
#include "board.h"
unsigned coral_watchdog_beats(void);
uint64_t coral_watchdog_sensors(void);
const char *coral_watchdog_failure(void);
bool coral_trial_finished(void);
}

namespace CoralWatch {
static struct coral_heartbeat state;
static IOLock *lock;
static thread_call_t timer;
static unsigned publishedBeats;
static uint64_t missingSensors;
static const char *firstFailure;
static unsigned initial;
static unsigned period;

static bool authorized(task_t owner)
{
    if (!owner || IOUserClient::clientHasPrivilege(owner,kIOClientPrivilegeAdministrator)!=kIOReturnSuccess)
        return false;
    OSObject *right=IOUserClient::copyClientEntitlement(owner,"com.apple.private.iowatchdog.user-access");
    bool allowed=right==kOSBooleanTrue;
    OSSafeReleaseNULL(right);
    return allowed;
}

// A callback already queued at an earlier deadline must recheck the clock.
// Client disconnect never cancels supervision. Only the daemon can renew it.
static void check(thread_call_param_t, thread_call_param_t)
{
    // The timed reset has its own short display interval. Once the trial
    // has ended there is no further check-in to request from user space.
    if (coral_trial_finished()) return;
    IOLockLock(lock);
    bool expired=coral_watch_due(&state,mach_absolute_time());
    if (!expired) thread_call_enter_delayed(timer,state.deadline);
    IOLockUnlock(lock);
    if (expired && !coral_trial_finished()) {
        const char *empty=nullptr;
        __atomic_compare_exchange_n(&firstFailure,&empty,"PANIC WD TIMEOUT",false,
                                    __ATOMIC_RELEASE,__ATOMIC_RELAXED);
        panic("watchdog timeout: Coral missed a watchdogd heartbeat");
    }
}

static IOReturn receive()
{
    IOLockLock(lock);
    uint64_t now=mach_absolute_time(), next;
    clock_interval_to_deadline(period,kSecondScale,&next);
    bool accepted=coral_watch_beat(&state,now,next);
    unsigned beats=state.count;
    if (accepted) {
        __atomic_store_n(&publishedBeats,beats,__ATOMIC_RELEASE);
        thread_call_enter_delayed(timer,next);
    }
    IOLockUnlock(lock);
    if (accepted && (beats<=2 || !(beats%10))) printf("CORAL WATCHDOG beats=%u\n",beats);
    return accepted ? kIOReturnSuccess : kIOReturnNotReady;
}
}

extern "C" unsigned coral_watchdog_beats(void)
{
    return __atomic_load_n(&CoralWatch::publishedBeats,__ATOMIC_ACQUIRE);
}

extern "C" uint64_t coral_watchdog_sensors(void)
{
    return __atomic_load_n(&CoralWatch::missingSensors,__ATOMIC_ACQUIRE);
}

extern "C" const char *coral_watchdog_failure(void)
{
    return __atomic_load_n(&CoralWatch::firstFailure,__ATOMIC_ACQUIRE);
}

// IOResources owns these services for the duration of the temporary boot.
class IOWatchdog : public IOService {
    OSDeclareDefaultStructors(IOWatchdog);
public:
    bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
};

class IOWatchdogUserClient : public IOUserClient {
    OSDeclareDefaultStructors(IOWatchdogUserClient);
public:
    bool initWithTask(task_t owner, void *security, UInt32 type) APPLE_KEXT_OVERRIDE;
    IOReturn clientClose() APPLE_KEXT_OVERRIDE;
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
        IOExternalMethodDispatch *, OSObject *, void *) APPLE_KEXT_OVERRIDE;
};

class CoralBootStage : public IOService {
    OSDeclareDefaultStructors(CoralBootStage);
public:
    bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
    IOReturn setProperties(OSObject *values) APPLE_KEXT_OVERRIDE;
};

OSDefineMetaClassAndStructors(IOWatchdog,IOService);
OSDefineMetaClassAndStructors(IOWatchdogUserClient,IOUserClient);
OSDefineMetaClassAndStructors(CoralBootStage,IOService);

bool IOWatchdog::start(IOService *provider)
{
    if (!IOService::start(provider) || !setProperty(kIOUserClientClassKey,"IOWatchdogUserClient"))
        return false;
    CoralWatch::lock=IOLockAlloc();
    if (!CoralWatch::lock) return false;
    CoralWatch::timer=thread_call_allocate(CoralWatch::check,nullptr);
    if (!CoralWatch::timer) {
        IOLockFree(CoralWatch::lock);
        CoralWatch::lock=nullptr;
        return false;
    }
    // The initial deadline ends on the first heartbeat. There is no
    // elapsed-time reset on the supervised direct UFS startup path.
    unsigned initial=CoralWatch::initial;
    CoralWatch::period=CONFIG_VIRTIO_BLK ? 300 : 45;
    clock_interval_to_deadline(initial,kSecondScale,&CoralWatch::state.deadline);
    thread_call_enter_delayed(CoralWatch::timer,CoralWatch::state.deadline);
    registerService();
    printf("CORAL WATCHDOG ready initial=%u interval=%u\n",initial,CoralWatch::period);
    return true;
}

bool IOWatchdogUserClient::initWithTask(task_t owner,void *security,UInt32 type)
{
    if (type!=1 || !CoralWatch::authorized(owner)) {
        printf("CORAL WATCHDOG open refused\n");
        return false;
    }
    bool ok=IOUserClient::initWithTask(owner,security,type);
    if (ok) printf("CORAL WATCHDOG client opened\n");
    return ok;
}

IOReturn IOWatchdogUserClient::clientClose()
{
    terminate();
    return kIOReturnSuccess;
}

IOReturn IOWatchdogUserClient::externalMethod(uint32_t selector,IOExternalMethodArguments *args,
    IOExternalMethodDispatch *, OSObject *, void *)
{
    if (!CoralWatch::authorized(current_task())) return kIOReturnNotPrivileged;
    if (!args || args->structureInputDescriptor || args->structureOutputDescriptor ||
        (args->structureInputSize && !args->structureInput) ||
        (args->structureOutputSize && !args->structureOutput) ||
        (args->scalarOutputCount && !args->scalarOutput)) return kIOReturnBadArgument;

    switch (coral_watch_method(selector,args->scalarInputCount,args->scalarOutputCount,
                              args->structureInputSize,args->structureOutputSize)) {
    case CORAL_WD_ENABLED:
        args->scalarOutput[0]=1;
        return kIOReturnSuccess;
    case CORAL_WD_DEFANGED:
        args->scalarOutput[0]=0;
        return kIOReturnSuccess;
    case CORAL_WD_BEAT:
        return CoralWatch::receive();
    case CORAL_WD_REPORT: {
        __atomic_store_n(&CoralWatch::missingSensors,
            coral_watch_sensors((const char *)args->structureInput,args->structureInputSize),
            __ATOMIC_RELEASE);
        const char *target=coral_watch_target((const char *)args->structureInput,args->structureInputSize);
        const char *empty=nullptr;
        __atomic_compare_exchange_n(&CoralWatch::firstFailure,&empty,coral_watch_failure(target),
                                    false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
        panic("userspace panic: watchdogd reported an expired service %s",target);
    }
    case CORAL_WD_IOKIT:
        // This backend has no hardware IOKit busy-time counters.
        memset(args->structureOutput,0,2);
        return kIOReturnSuccess;
    case CORAL_WD_INVALID:
        return kIOReturnBadArgument;
    default:
        return kIOReturnUnsupported;
    }
}

// Keep the daemon's boot-stage reports in the transient IORegistry.
bool CoralBootStage::start(IOService *provider)
{
    if (!IOService::start(provider) || !setProperty("IOPMUPrimary",1,32)) return false;
    registerService();
    return true;
}

IOReturn CoralBootStage::setProperties(OSObject *values)
{
    if (!CoralWatch::authorized(current_task())) return kIOReturnNotPrivileged;
    OSDictionary *dict=OSDynamicCast(OSDictionary,values);
    if (!dict || dict->getCount()!=1) return kIOReturnBadArgument;
    OSNumber *stage=OSDynamicCast(OSNumber,dict->getObject("IOPMUBootStage"));
    if (stage && stage->unsigned64BitValue()<=255)
        return setProperty("IOPMUBootStage",stage) ? kIOReturnSuccess : kIOReturnNoMemory;
    OSString *app=OSDynamicCast(OSString,dict->getObject("IOPMUBootAppName"));
    if (app && app->getLength()<=255)
        return setProperty("IOPMUBootAppName",app) ? kIOReturnSuccess : kIOReturnNoMemory;
    return kIOReturnBadArgument;
}

static bool coral_publish_watch_service(IOService *service,IOService *parent)
{
    if (!service) return false;
    bool started=false;
    if (service->init() && service->attach(parent)) {
        started=service->start(parent);
        if (!started) service->detach(parent);
    }
    service->release();
    return started;
}

static void coral_watchdog_start(void)
{
    uint32_t seconds=0;
    const struct hakios_board *board=hakios_board();
    if (!board || strcmp(board->name,"coral") || strcmp(board->soc,"sm8150") ||
        !PE_parse_boot_argn("coral_reset_after",&seconds,sizeof(seconds))) return;
#if CORAL_DSU
    uint32_t direct=0;
    if (seconds || !PE_parse_boot_argn("coral_dsu",&direct,sizeof(direct)) || direct!=1) return;
#else
    if (!CONFIG_SPARSE_IMAGE ||
        (CONFIG_VIRTIO_BLK ? seconds!=5400u : (seconds && seconds!=180u && seconds!=240u && seconds!=420u))) return;
#endif
    CoralWatch::initial=CONFIG_VIRTIO_BLK ? 1800u : (seconds ? seconds : 3600u);
    IOService *parent=IOService::getResourceService();
#ifdef CORAL_WD_TRIAL
#if !CORAL_DSU || !defined(CORAL_DATA) || defined(CORAL_DATA_INIT) || CONFIG_VIRTIO_BLK
#error "Watchdog comparison requires existing physical Pixel Data"
#endif
    // Match the Mi 9 UI demo. Never publish the timer if the matching
    // daemon is excluded by the temporary launchd preference. Keep PMU
    // boot-stage reporting. Sensor and charging supervision are separate.
    if (!parent || !coral_publish_watch_service(OSTypeAlloc(CoralBootStage),parent))
        printf("CORAL BOOT STAGE registration failed\n");
    printf("CORAL TRIAL NO IOWATCHDOG\n");
#else
    if (!parent || !coral_publish_watch_service(OSTypeAlloc(CoralBootStage),parent) ||
        !coral_publish_watch_service(OSTypeAlloc(IOWatchdog),parent))
        printf("CORAL WATCHDOG registration failed\n");
#endif
}
