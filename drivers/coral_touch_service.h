// SPDX-License-Identifier: APSL-2.0
// Built-in Pixel FTM5 touchscreen and PMIC consumer controls. Independent
// providers, queue ownership, sender IDs and locks. No event submission API.
#pragma once
#include <IOKit/IOSharedDataQueue.h>

extern "C" uint64_t coral_touch_begin(void);
extern "C" void coral_touch_send(void *bytes,unsigned length);
extern "C" unsigned coral_touch_activity(void);
extern "C" void coral_touch_end(void);

#include "coral_consumer.h"
static_assert(sizeof(coral_key_event)==60,"IOHID keyboard event size");
extern "C" bool coral_keys_begin(unsigned usable);
extern "C" void coral_key_change(unsigned key,bool down);
extern "C" void coral_keys_retry(void);
extern "C" void coral_keys_end(void);
extern "C" unsigned coral_keys_activity(void);

namespace CoralInput {
enum {
    CAPACITY=16384, PUBLISHED=1, OPENED=2, MAPPED=4, NOTIFY=8,
    SENT=16, DROPPED=32, CLOSED=64, STOPPED=128, LIVE=1u<<24
};
struct Channel {
    IOLock *lock;
    IOHIDEventService *device;
    IOSharedDataQueue *active;
    unsigned activity;
    void mark(unsigned bits) { __atomic_fetch_or(&activity,bits,__ATOMIC_RELEASE); }
    unsigned read() const { return __atomic_load_n(&activity,__ATOMIC_ACQUIRE); }
    IOHIDEventService *provider() const { return __atomic_load_n(&device,__ATOMIC_ACQUIRE); }
};
static Channel screen,keys;
// The queue owner also owns the set of keys delivered to it.
static unsigned held,retry;
static void close(Channel *c)
{
    c->active=nullptr;
    __atomic_fetch_and(&c->activity,~LIVE,__ATOMIC_RELEASE);
    if (c==&keys) {
        held=0;
        __atomic_store_n(&retry,0,__ATOMIC_RELEASE);
    }
    c->mark(CLOSED);
}
}

extern "C" unsigned coral_touch_activity(void) { return CoralInput::screen.read(); }
extern "C" unsigned coral_keys_activity(void) { return CoralInput::keys.read(); }

class CoralInputUserClient : public IOUserClient {
    OSDeclareDefaultStructors(CoralInputUserClient);
    CoralInput::Channel *channel;
    IOSharedDataQueue *events;
    mach_port_t port;
    bool closed,mapped;
    void updateLive()
    {
        if (channel->active!=events) return;
        if (port && mapped) channel->mark(CoralInput::LIVE);
        else __atomic_fetch_and(&channel->activity,~CoralInput::LIVE,__ATOMIC_RELEASE);
    }
    void disconnect();
public:
    bool initWithTask(task_t owner,void *security,UInt32 type) APPLE_KEXT_OVERRIDE;
    bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
    IOReturn clientClose() APPLE_KEXT_OVERRIDE;
    void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
    void free() APPLE_KEXT_OVERRIDE;
    IOReturn clientMemoryForType(UInt32,IOOptionBits *,IOMemoryDescriptor **) APPLE_KEXT_OVERRIDE;
    IOReturn registerNotificationPort(mach_port_t,UInt32,UInt32) APPLE_KEXT_OVERRIDE;
    IOReturn externalMethod(uint32_t,IOExternalMethodArguments *,
        IOExternalMethodDispatch *,OSObject *,void *) APPLE_KEXT_OVERRIDE;
};
OSDefineMetaClassAndStructors(CoralInputUserClient,IOUserClient);

bool CoralInputUserClient::initWithTask(task_t owner,void *security,UInt32 type)
{
    channel=nullptr;
    events=nullptr;
    if (!owner || type!=0x65737563u) return false;
    OSObject *right=copyClientEntitlement(owner,"com.apple.hid.system.user-access-service");
    bool allowed=right==kOSBooleanTrue;
    OSSafeReleaseNULL(right);
    if (!allowed || !IOUserClient::initWithTask(owner,security,type)) return false;
    events=IOSharedDataQueue::withCapacity(CoralInput::CAPACITY);
    port=MACH_PORT_NULL;
    closed=false;
    mapped=false;
    return events!=nullptr;
}

bool CoralInputUserClient::start(IOService *provider)
{
    // IOService attaches a new user client after initWithTask. Bind only
    // to the actual publishing provider, never to a caller-supplied ID.
    if (!provider) return false;
    if (provider==CoralInput::screen.provider()) channel=&CoralInput::screen;
    else if (provider==CoralInput::keys.provider()) channel=&CoralInput::keys;
    else return false;
    return IOUserClient::start(provider);
}

void CoralInputUserClient::disconnect()
{
    if (!events || !channel) return;
    IOLockLock(channel->lock);
    closed=true;
    if (channel->active==events) {
        CoralInput::close(channel);
    }
    events->setNotificationPort(MACH_PORT_NULL);
    mach_port_t old=port;
    port=MACH_PORT_NULL;
    IOLockUnlock(channel->lock);
    if (old) releaseNotificationPort(old);
}

IOReturn CoralInputUserClient::clientClose()
{
    disconnect();
    terminate();
    return kIOReturnSuccess;
}

void CoralInputUserClient::stop(IOService *provider)
{
    disconnect();
    IOUserClient::stop(provider);
}

void CoralInputUserClient::free()
{
    disconnect();
    OSSafeReleaseNULL(events);
    IOUserClient::free();
}

IOReturn CoralInputUserClient::registerNotificationPort(mach_port_t next,UInt32,UInt32)
{
    if (!channel) return kIOReturnOffline;
    IOLockLock(channel->lock);
    if (closed || !events) {
        IOLockUnlock(channel->lock);
        return kIOReturnOffline;
    }
    mach_port_t old=port;
    events->setNotificationPort(next);
    port=next;
    if (next) channel->mark(CoralInput::NOTIFY);
    updateLive();
    IOLockUnlock(channel->lock);
    if (old) releaseNotificationPort(old);
    return kIOReturnSuccess;
}

IOReturn CoralInputUserClient::clientMemoryForType(UInt32 type,IOOptionBits *options,
                                                        IOMemoryDescriptor **memory)
{
    if (type || !options || !memory) return kIOReturnBadArgument;
    *options=0;
    *memory=nullptr;
    if (!channel) return kIOReturnOffline;
    IOLockLock(channel->lock);
    if (!closed && events) *memory=events->getMemoryDescriptor();
    if (*memory) {
        mapped=true;
        channel->mark(CoralInput::MAPPED);
        updateLive();
    }
    IOLockUnlock(channel->lock);
    if (!*memory) return kIOReturnNoMemory;
    return kIOReturnSuccess;
}

IOReturn CoralInputUserClient::externalMethod(uint32_t selector,IOExternalMethodArguments *args,
    IOExternalMethodDispatch *,OSObject *,void *)
{
    if (selector>1) return kIOReturnUnsupported;
    if (!args || args->scalarInputCount!=1 || args->scalarOutputCount ||
        args->structureInputDescriptor || args->structureInputSize || args->asyncReferenceCount ||
        args->structureOutputSize || args->structureOutputDescriptor || args->structureVariableOutputData)
        return kIOReturnBadArgument;
    IOReturn result=kIOReturnSuccess;
    if (!channel) return kIOReturnOffline;
    IOLockLock(channel->lock);
    if (closed || !events || !channel->provider() || getProvider()!=channel->provider() ||
        isInactive() || (channel->read()&CoralInput::STOPPED))
        result=kIOReturnOffline;
    else if (!selector) {
        if (channel->active)
            result=channel->active==events ? kIOReturnStillOpen : kIOReturnExclusiveAccess;
        else {
            channel->active=events;
            channel->mark(CoralInput::OPENED);
            updateLive();
        }
    } else if (channel->active==events) {
        CoralInput::close(channel);
    } else result=kIOReturnNotOpen;
    IOLockUnlock(channel->lock);
    return result;
}

// Each hardware thread publishes once, after validating its controller.
// One provider can keep operating when the other is missing or offline.
namespace CoralInput {
static uint64_t publish(Channel *c)
{
    IOService *parent=IOService::getPlatform();
    if (!parent || c->lock) return 0;
    c->lock=IOLockAlloc();
    if (!c->lock) return 0;
    bool touch=c==&screen;
    unsigned page=touch ? 0x0d : 0x0c,usage=touch ? 4 : 1;
    auto *s=OSTypeAlloc(IOHIDEventService);
    if (!s || !s->init() ||
        !s->configureHID(page,usage,touch ? "Coral FTM5 touchscreen" : "Coral side and volume keys",
                         touch ? 0x104 : 0x105,CAPACITY,"CoralInputUserClient") ||
        !s->setProperty("Transport",touch ? "SPI" : "SPMI") ||
        (touch && !s->setProperty("DisplayIntegrated",kOSBooleanTrue)) ||
        !s->setProperty("DeviceUsagePage",page,32) || !s->setProperty("DeviceUsage",usage,32) ||
        !s->setProperty("ReportInterval",touch ? 8000 : 16000,32) || !s->attach(parent)) {
        OSSafeReleaseNULL(s);
        IOLockFree(c->lock);
        c->lock=nullptr;
        return 0;
    }
    if (!s->start(parent) || !s->getRegistryEntryID()) {
        s->detach(parent);
        s->release();
        IOLockFree(c->lock);
        c->lock=nullptr;
        return 0;
    }
    __atomic_store_n(&c->device,s,__ATOMIC_RELEASE);
    s->registerService();
    c->mark(PUBLISHED);
    return s->getRegistryEntryID();
}

static void finish(Channel *c)
{
    IOHIDEventService *s=c->provider();
    if (!s) return;
    IOLockLock(c->lock);
    if (c->active) close(c);
    c->mark(STOPPED);
    IOLockUnlock(c->lock);
    s->terminate();
}
}

extern "C" uint64_t coral_touch_begin(void)
{
    return CoralInput::publish(&CoralInput::screen);
}

extern "C" void coral_touch_send(void *bytes,unsigned length)
{
    using namespace CoralInput;
    if (!bytes || length<236 || length>1172 || (length-28)%104 || !screen.lock) return;
    IOLockLock(screen.lock);
    if (screen.active) screen.mark(screen.active->enqueue(bytes,length) ? SENT : DROPPED);
    IOLockUnlock(screen.lock);
}

extern "C" void coral_touch_end(void) { CoralInput::finish(&CoralInput::screen); }

extern "C" bool coral_keys_begin(unsigned usable)
{
    using namespace CoralInput;
    if (!usable || (usable&~7u) || !publish(&keys)) return false;
    keys.mark(usable<<8);
    return true;
}

// No press is replayed across a reconnect. Only a reader which received
// a down can receive the matching up. Retry a full queue's release from
// the existing 16 ms poll loop so a momentary press cannot stick.
extern "C" void coral_key_change(unsigned key,bool down)
{
    using namespace CoralInput;
    if (!key || key>3 || !keys.provider()) return;
    unsigned bit=1u<<(key-1);
    if (!(keys.read()&(bit<<8))) return;
    keys.mark(bit<<12);
    IOLockLock(keys.lock);
    if (keys.active && !!(held&bit)!=down) {
        coral_key_event packet;
        if (coral_key_encode(&packet,key,down,mach_absolute_time(),keys.provider()->getRegistryEntryID()) &&
            keys.active->enqueue(&packet,sizeof(packet))) {
            held^=bit;
            __atomic_fetch_and(&retry,~bit,__ATOMIC_RELEASE);
            keys.mark(SENT|(bit<<(down ? 16 : 20)));
        } else {
            keys.mark(DROPPED);
            if (!down) __atomic_fetch_or(&retry,bit,__ATOMIC_RELEASE);
        }
    }
    IOLockUnlock(keys.lock);
}

extern "C" void coral_keys_retry(void)
{
    unsigned pending=__atomic_load_n(&CoralInput::retry,__ATOMIC_ACQUIRE);
    for (unsigned key=1;pending && key<=3;key++,pending>>=1)
        if (pending&1) coral_key_change(key,false);
}

extern "C" void coral_keys_end(void) { CoralInput::finish(&CoralInput::keys); }
