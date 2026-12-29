// SPDX-License-Identifier: APSL-2.0
// Once, before user space. Check both registry planes without starting a
// radio, requesting a user client or waiting for a service to appear.
#pragma once
#include "coral_ufs_profile.h"
#if CORAL_DSU && defined(CORAL_NATIVE) && !defined(CORAL_BENCH)
#include <libkern/c++/OSData.h>

static unsigned coral_mac_bits;
extern "C" unsigned coral_mac_state(void);
extern "C" unsigned coral_mac_state(void)
{
    return __atomic_load_n(&coral_mac_bits,__ATOMIC_ACQUIRE);
}

static const uint8_t *coral_local_address(IORegistryEntry *entry,const char *key)
{
    if (!entry) return nullptr;
    OSData *data=OSDynamicCast(OSData,entry->getProperty(key));
    if (!data || data->getLength()!=6) return nullptr;
    const uint8_t *bytes=static_cast<const uint8_t *>(data->getBytesNoCopy());
    return bytes && (bytes[0]&3)==2 ? bytes : nullptr;
}

static void coral_platform_lookup(IOService *platform,IOService *root)
{
    IORegistryEntry *chosen=IORegistryEntry::fromPath("IODeviceTree:/chosen");
    const uint8_t *wifi=coral_local_address(chosen,"mac-address-wifi0");
    const uint8_t *bt=coral_local_address(chosen,"mac-address-bluetooth0");
    unsigned mask=wifi ? 1u : 0;
    if (bt && wifi && memcmp(wifi,bt,6)) mask|=2;
    OSIterator *iter=platform->getChildIterator(gIOServicePlane);
    if (iter) {
        while (OSObject *obj=iter->getNextObject()) {
            IOService *node=OSDynamicCast(IOService,obj);
            if (!node || strcmp(node->getName(),"wlan")) continue;
            const uint8_t *local=coral_local_address(node,"local-mac-address");
            if (local && wifi && !memcmp(wifi,local,6)) mask|=4;
        }
        iter->release();
    }
    OSString *label=OSDynamicCast(OSString,root->getProperty(kIOPlatformSerialNumberKey));
    if (label && label->getLength()==12 && !strncmp(label->getCStringNoCopy(),"LAB",3)) mask|=8;
    OSSafeReleaseNULL(chosen);
    __atomic_store_n(&coral_mac_bits,mask|16,__ATOMIC_RELEASE);
}
#else
static void coral_platform_lookup(IOService *,IOService *) {}
#endif
