// SPDX-License-Identifier: APSL-2.0
// Queue-less, polled IOHID temperature services. Only the board sampler
// supplies data. The client cannot program the sensors or publish events.
#pragma once
#include <IOKit/IOKitKeys.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include "coral_hid_temp.h"
#include "coral_ufs_profile.h"
#if CORAL_DSU
extern "C" void coral_temp_delivery(unsigned channel,bool success);
#endif

extern "C" void coral_temp_publish(unsigned channel, bool valid, int celsius100);
extern "C" uint64_t coral_temp_activity(unsigned bank);

namespace CoralTemp {
static const char *const products[]={
    "Avg: pACC Temp Sensor0", "Max: pACC Temp Sensor0",
    "Avg: pACC Temp Sensor1", "Max: pACC Temp Sensor1",
    "Avg: eACC Temp Sensor0", "Max: eACC Temp Sensor0", "TG0B",
    "Avg: GPU MTR Temp Sensor2", "Max: GPU MTR Temp Sensor2",
    "Avg: GPU MTR Temp Sensor3", "Avg: ANE MTR Temp Sensor0", "Max: ANE MTR Temp Sensor0",
#define DOMAIN_PRODUCTS(key,name,bits) "Avg: " name, "Max: " name,
    CORAL_DOMAINS(DOMAIN_PRODUCTS)
#undef DOMAIN_PRODUCTS
};
static_assert(sizeof(products)/sizeof(products[0])==CORAL_TEMP_COUNT && CORAL_TEMP_COUNT<=32,
              "temperature products and activity masks must cover every channel");
static IOLock *lock;
static uint64_t lifetime;
static uint64_t activity[2];
static void mark(unsigned channel,unsigned shift)
{
    if (channel<CORAL_TEMP_COUNT)
        __atomic_fetch_or(&activity[channel/16],coral_temp_bit(channel,shift),__ATOMIC_RELEASE);
}
}

extern "C" uint64_t coral_temp_activity(unsigned bank)
{
    return bank<2 ? __atomic_load_n(&CoralTemp::activity[bank],__ATOMIC_ACQUIRE) : 0;
}

class IOHIDEventService : public IOService {
    OSDeclareDefaultStructors(IOHIDEventService);
    unsigned channel;
    int value;
    uint64_t stamp;
public:
    bool configure(unsigned ch);
    bool configureHID(unsigned pageNumber,unsigned usageNumber,const char *product,
                      unsigned location,unsigned queueBytes,const char *client);
    void update(bool valid,int temperature);
    unsigned index() const { return channel; }
    bool read(coral_temp_event *event);
};

class IOHIDEventServiceUserClient : public IOUserClient {
    OSDeclareDefaultStructors(IOHIDEventServiceUserClient);
    bool opened;
    IOReturn handleRequest(IOHIDEventService *source,uint32_t selector,IOExternalMethodArguments *args);
public:
    bool initWithTask(task_t owner,void *security,UInt32 type) APPLE_KEXT_OVERRIDE;
    IOReturn clientClose() APPLE_KEXT_OVERRIDE;
    IOReturn externalMethod(uint32_t selector,IOExternalMethodArguments *args,
        IOExternalMethodDispatch *,OSObject *,void *) APPLE_KEXT_OVERRIDE;
};

OSDefineMetaClassAndStructors(IOHIDEventService,IOService);
OSDefineMetaClassAndStructors(IOHIDEventServiceUserClient,IOUserClient);

bool IOHIDEventService::configure(unsigned ch)
{
    channel=ch;
    return ch<CORAL_TEMP_COUNT &&
        configureHID(0xff00,5,CoralTemp::products[ch],ch+1,0,"IOHIDEventServiceUserClient") &&
        setProperty("ReportInterval",0ULL,32);
}

bool IOHIDEventService::configureHID(unsigned pageNumber,unsigned usageNumber,const char *product,
                                    unsigned location,unsigned queueBytes,const char *client)
{
    OSNumber *page=OSNumber::withNumber(pageNumber,32);
    OSNumber *usage=OSNumber::withNumber(usageNumber,32);
    OSArray *pairs=OSArray::withCapacity(1);
    OSDictionary *pair=OSDictionary::withCapacity(2);
    OSDictionary *plugins=OSDictionary::withCapacity(2);
    OSString *lib=OSString::withCString("IOHIDFamily.kext/PlugIns/IOHIDLib.plugin");
    bool ok=page && usage && pair && pairs && plugins && lib &&
        pair->setObject("DeviceUsagePage",page) && pair->setObject("DeviceUsage",usage) &&
        pairs->setObject(pair) && setProperty("DeviceUsagePairs",pairs) &&
        setProperty("PrimaryUsagePage",page) && setProperty("PrimaryUsage",usage) &&
        setProperty("Built-In",kOSBooleanTrue) && setProperty("HIDServiceSupport",kOSBooleanTrue) &&
        setProperty("Product",product) && setProperty("QueueSize",queueBytes,32) &&
        setProperty("LocationID",location,32) &&
        plugins->setObject("7DDEECA8-A7B4-11DA-8A0E-0014519758EF",lib) &&
        plugins->setObject("FA12FA38-6F1A-11D4-BA0C-0005028F18D5",lib) &&
        setProperty("IOCFPlugInTypes",plugins) &&
        setProperty(kIOUserClientClassKey,client);
    OSSafeReleaseNULL(lib);
    OSSafeReleaseNULL(plugins);
    OSSafeReleaseNULL(pair);
    OSSafeReleaseNULL(pairs);
    OSSafeReleaseNULL(usage);
    OSSafeReleaseNULL(page);
    return ok;
}

void IOHIDEventService::update(bool valid,int temperature)
{
    IOLockLock(CoralTemp::lock);
    stamp=valid ? mach_absolute_time() : 0;
    value=valid ? temperature : 0;
    IOLockUnlock(CoralTemp::lock);
}

bool IOHIDEventService::read(coral_temp_event *event)
{
    IOLockLock(CoralTemp::lock);
    int t=value;
    uint64_t time=stamp;
    IOLockUnlock(CoralTemp::lock);
    return coral_temp_encode(event,t,getRegistryEntryID(),time,mach_absolute_time(),CoralTemp::lifetime);
}

bool IOHIDEventServiceUserClient::initWithTask(task_t owner,void *security,UInt32 type)
{
    if (!owner || type!=0x65737563u) return false; // 'esuc'
    OSObject *right=copyClientEntitlement(owner,"com.apple.hid.system.user-access-service");
    bool allowed=right==kOSBooleanTrue;
    OSSafeReleaseNULL(right);
    if (!allowed) return false;
    opened=false;
    return IOUserClient::initWithTask(owner,security,type);
}

IOReturn IOHIDEventServiceUserClient::clientClose()
{
    __atomic_store_n(&opened,false,__ATOMIC_RELEASE);
    terminate();
    return kIOReturnSuccess;
}

IOReturn IOHIDEventServiceUserClient::externalMethod(uint32_t selector,
    IOExternalMethodArguments *args,IOExternalMethodDispatch *,OSObject *,void *)
{
    auto *source=OSDynamicCast(IOHIDEventService,getProvider());
    if (!source || isInactive() || source->isInactive()) return kIOReturnOffline;
    IOReturn result=handleRequest(source,selector,args);
#if CORAL_DSU
    if (selector==2 || selector==4) coral_temp_delivery(source->index(),result==kIOReturnSuccess);
#endif
    return result;
}

IOReturn IOHIDEventServiceUserClient::handleRequest(IOHIDEventService *source,
    uint32_t selector,IOExternalMethodArguments *args)
{
    if (!args || args->scalarOutputCount || args->structureInputDescriptor ||
        args->structureInputSize || args->asyncReferenceCount) return kIOReturnBadArgument;
    if (selector<=1) {
        if (args->scalarInputCount!=1 || args->structureOutputSize ||
            args->structureOutputDescriptor || args->structureVariableOutputData)
            return kIOReturnBadArgument;
        bool previous=__atomic_exchange_n(&opened,selector==0,__ATOMIC_ACQ_REL);
        if (!selector) {
            if (previous) return kIOReturnStillOpen;
            CoralTemp::mark(source->index(),CORAL_TEMP_OPENED);
        }
        return kIOReturnSuccess;
    }
    if (!__atomic_load_n(&opened,__ATOMIC_ACQUIRE)) return kIOReturnNotOpen;
    if (selector!=2 && selector!=4) return kIOReturnUnsupported;
    if (selector==2 && (args->scalarInputCount!=2 || !args->scalarInput ||
                        args->scalarInput[0]!=15)) return kIOReturnBadArgument;
    if (selector==4 && (args->scalarInputCount || !args->structureVariableOutputData))
        return kIOReturnBadArgument;
    coral_temp_event event;
    if (!source->read(&event)) return kIOReturnNotReady;
    if (selector==4) {
        OSData *data=OSData::withBytes(&event,sizeof(event));
        if (!data) return kIOReturnNoMemory;
        *args->structureVariableOutputData=data;
    } else if (auto *buffer=args->structureOutputDescriptor) {
        if (buffer->getLength()<sizeof(event)) return kIOReturnNoSpace;
        IOReturn status=buffer->prepare();
        if (status) return status;
        IOByteCount bytes=buffer->writeBytes(0,&event,sizeof(event));
        status=buffer->complete();
        if (status || bytes!=sizeof(event)) return kIOReturnIOError;
        args->structureOutputDescriptorSize=sizeof(event);
    } else {
        if (!args->structureOutput || args->structureOutputSize<sizeof(event))
            return kIOReturnNoSpace;
        memcpy(args->structureOutput,&event,sizeof(event));
        args->structureOutputSize=sizeof(event);
    }
    CoralTemp::mark(source->index(),CORAL_TEMP_COPIED);
    return kIOReturnSuccess;
}

// Only the sensor thread registers sources. Once visible, a source stays
// attached for this boot. Bad samples immediately invalidate its data.
extern "C" void coral_temp_publish(unsigned ch,bool valid,int celsius100)
{
    static IOHIDEventService *services[CORAL_TEMP_COUNT];
    if (ch>=CORAL_TEMP_COUNT) return;
    if (services[ch]) {
        services[ch]->update(valid,celsius100);
        return;
    }
    if (!valid) return;
    if (!CoralTemp::lock) {
        CoralTemp::lock=IOLockAlloc();
        if (!CoralTemp::lock) return;
        clock_interval_to_absolutetime_interval(5,kSecondScale,&CoralTemp::lifetime);
    }
    IOService *parent=IOService::getPlatform();
    if (!parent) return;
    auto *s=OSTypeAlloc(IOHIDEventService);
    if (!s || !s->init() || !s->configure(ch) || !s->attach(parent)) {
        OSSafeReleaseNULL(s);
        return;
    }
    if (!s->start(parent)) {
        s->detach(parent);
        s->release();
        return;
    }
    s->update(true,celsius100);
    services[ch]=s;
    s->registerService();
    CoralTemp::mark(ch,CORAL_TEMP_PUBLISHED);
}

#include "coral_touch_service.h"
