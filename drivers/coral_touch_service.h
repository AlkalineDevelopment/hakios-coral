// SPDX-License-Identifier: APSL-2.0
// Built-in digitizer for the Pixel 4 XL. Included once from the IOHID service.
// Only the physical FTM5 thread produces events. No user-space event input.
#pragma once
#include <IOKit/IOSharedDataQueue.h>

extern "C" uint64_t coral_touch_begin(void);
extern "C" void coral_touch_send(void *bytes,unsigned length);
extern "C" unsigned coral_touch_activity(void);
extern "C" void coral_touch_end(void);

namespace CoralTouch {
enum {
    CAPACITY=16384, PUBLISHED=1, OPENED=2, MAPPED=4, NOTIFY=8,
    SENT=16, DROPPED=32, CLOSED=64, STOPPED=128
};
static IOLock *lock;
static IOSharedDataQueue *active;
static IOHIDEventService *device;
static unsigned activity;

static void mark(unsigned flags)
{
    __atomic_fetch_or(&activity,flags,__ATOMIC_RELEASE);
}
}

extern "C" unsigned coral_touch_activity(void)
{
    return __atomic_load_n(&CoralTouch::activity,__ATOMIC_ACQUIRE);
}

class CoralDigitizerUserClient : public IOUserClient {
    OSDeclareDefaultStructors(CoralDigitizerUserClient);
    IOSharedDataQueue *events;
    mach_port_t port;
    bool closed;
    void disconnect();
public:
    bool initWithTask(task_t owner,void *security,UInt32 type) APPLE_KEXT_OVERRIDE;
    IOReturn clientClose() APPLE_KEXT_OVERRIDE;
    void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
    void free() APPLE_KEXT_OVERRIDE;
    IOReturn clientMemoryForType(UInt32,IOOptionBits *,IOMemoryDescriptor **) APPLE_KEXT_OVERRIDE;
    IOReturn registerNotificationPort(mach_port_t,UInt32,UInt32) APPLE_KEXT_OVERRIDE;
    IOReturn externalMethod(uint32_t,IOExternalMethodArguments *,
        IOExternalMethodDispatch *,OSObject *,void *) APPLE_KEXT_OVERRIDE;
};
OSDefineMetaClassAndStructors(CoralDigitizerUserClient,IOUserClient);

bool CoralDigitizerUserClient::initWithTask(task_t owner,void *security,UInt32 type)
{
    if (!owner || type!=0x65737563u || !CoralTouch::lock) return false;
    OSObject *right=copyClientEntitlement(owner,"com.apple.hid.system.user-access-service");
    bool allowed=right==kOSBooleanTrue;
    OSSafeReleaseNULL(right);
    if (!allowed || !IOUserClient::initWithTask(owner,security,type)) return false;
    events=IOSharedDataQueue::withCapacity(CoralTouch::CAPACITY);
    port=MACH_PORT_NULL;
    closed=false;
    return events!=nullptr;
}

void CoralDigitizerUserClient::disconnect()
{
    if (!events) return;
    IOLockLock(CoralTouch::lock);
    closed=true;
    if (CoralTouch::active==events) {
        CoralTouch::active=nullptr;
        CoralTouch::mark(CoralTouch::CLOSED);
    }
    events->setNotificationPort(MACH_PORT_NULL);
    mach_port_t old=port;
    port=MACH_PORT_NULL;
    IOLockUnlock(CoralTouch::lock);
    if (old) releaseNotificationPort(old);
}

IOReturn CoralDigitizerUserClient::clientClose()
{
    disconnect();
    terminate();
    return kIOReturnSuccess;
}

void CoralDigitizerUserClient::stop(IOService *provider)
{
    disconnect();
    IOUserClient::stop(provider);
}

void CoralDigitizerUserClient::free()
{
    disconnect();
    OSSafeReleaseNULL(events);
    IOUserClient::free();
}

IOReturn CoralDigitizerUserClient::registerNotificationPort(mach_port_t next,UInt32,UInt32)
{
    IOLockLock(CoralTouch::lock);
    if (closed || !events) {
        IOLockUnlock(CoralTouch::lock);
        return kIOReturnOffline;
    }
    mach_port_t old=port;
    events->setNotificationPort(next);
    port=next;
    if (next) CoralTouch::mark(CoralTouch::NOTIFY);
    IOLockUnlock(CoralTouch::lock);
    if (old) releaseNotificationPort(old);
    return kIOReturnSuccess;
}

IOReturn CoralDigitizerUserClient::clientMemoryForType(UInt32 type,IOOptionBits *options,
                                                        IOMemoryDescriptor **memory)
{
    if (type || !options || !memory) return kIOReturnBadArgument;
    *options=0;
    *memory=nullptr;
    IOLockLock(CoralTouch::lock);
    if (!closed && events) *memory=events->getMemoryDescriptor();
    IOLockUnlock(CoralTouch::lock);
    if (!*memory) return kIOReturnNoMemory;
    CoralTouch::mark(CoralTouch::MAPPED);
    return kIOReturnSuccess;
}

IOReturn CoralDigitizerUserClient::externalMethod(uint32_t selector,IOExternalMethodArguments *args,
    IOExternalMethodDispatch *,OSObject *,void *)
{
    if (selector>1) return kIOReturnUnsupported;
    if (!args || args->scalarInputCount!=1 || args->scalarOutputCount ||
        args->structureInputDescriptor || args->structureInputSize || args->asyncReferenceCount ||
        args->structureOutputSize || args->structureOutputDescriptor || args->structureVariableOutputData)
        return kIOReturnBadArgument;
    IOReturn result=kIOReturnSuccess;
    IOLockLock(CoralTouch::lock);
    if (closed || !events || !CoralTouch::device || getProvider()!=CoralTouch::device ||
        isInactive() || (coral_touch_activity()&CoralTouch::STOPPED))
        result=kIOReturnOffline;
    else if (!selector) {
        if (CoralTouch::active)
            result=CoralTouch::active==events ? kIOReturnStillOpen : kIOReturnExclusiveAccess;
        else {
            CoralTouch::active=events;
            CoralTouch::mark(CoralTouch::OPENED);
        }
    } else if (CoralTouch::active==events) {
        CoralTouch::active=nullptr;
        CoralTouch::mark(CoralTouch::CLOSED);
    } else result=kIOReturnNotOpen;
    IOLockUnlock(CoralTouch::lock);
    return result;
}

// Single registration from the verified FTS thread after the controller
// has acknowledged sensing. Publication and the queue outlive that thread.
extern "C" uint64_t coral_touch_begin(void)
{
    IOService *parent=IOService::getPlatform();
    if (!parent || CoralTouch::lock) return 0;
    CoralTouch::lock=IOLockAlloc();
    if (!CoralTouch::lock) return 0;
    auto *s=OSTypeAlloc(IOHIDEventService);
    if (!s || !s->init() ||
        !s->configureHID(0x0d,4,"Coral FTM5 touchscreen",0x104,CoralTouch::CAPACITY,
                         "CoralDigitizerUserClient") ||
        !s->setProperty("Transport","SPI") || !s->setProperty("DisplayIntegrated",kOSBooleanTrue) ||
        !s->setProperty("DeviceUsagePage",13,32) || !s->setProperty("DeviceUsage",4,32) ||
        !s->setProperty("ReportInterval",8000,32) || !s->attach(parent)) {
        OSSafeReleaseNULL(s);
        IOLockFree(CoralTouch::lock);
        CoralTouch::lock=nullptr;
        return 0;
    }
    if (!s->start(parent) || !s->getRegistryEntryID()) {
        s->detach(parent);
        s->release();
        return 0;
    }
    CoralTouch::device=s;
    s->registerService();
    CoralTouch::mark(CoralTouch::PUBLISHED);
    return s->getRegistryEntryID();
}

extern "C" void coral_touch_send(void *bytes,unsigned length)
{
    if (!bytes || length<236 || length>1172 || (length-28)%104 || !CoralTouch::lock) return;
    IOLockLock(CoralTouch::lock);
    if (CoralTouch::active)
        CoralTouch::mark(CoralTouch::active->enqueue(bytes,length) ?
                         CoralTouch::SENT : CoralTouch::DROPPED);
    IOLockUnlock(CoralTouch::lock);
}

extern "C" void coral_touch_end(void)
{
    if (!CoralTouch::lock || !CoralTouch::device) return;
    IOLockLock(CoralTouch::lock);
    CoralTouch::active=nullptr;
    CoralTouch::mark(CoralTouch::STOPPED);
    IOLockUnlock(CoralTouch::lock);
    CoralTouch::device->terminate();
}
