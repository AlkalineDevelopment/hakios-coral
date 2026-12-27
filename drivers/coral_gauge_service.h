// SPDX-License-Identifier: APSL-2.0
// A partial IOPMPowerSource for the live Coral gauge. Only report data we
// actually read. In particular, pack voltage says nothing about AC power,
// charge state, instantaneous current, cell health or remaining runtime.
#pragma once
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/pwr_mgt/IOPMPowerSource.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSSymbol.h>

extern "C" bool coral_gauge_publish(bool valid, int temperature, unsigned mv, unsigned percent);

class CoralBattery : public IOPMPowerSource {
    OSDeclareDefaultStructors(CoralBattery);
public:
    bool sample(int temperature, unsigned mv, unsigned percent)
    {
        const OSSymbol *key=OSSymbol::withCString("Temperature");
        OSNumber *value=OSNumber::withNumber((uint32_t)temperature,32);
        bool ok=key && value;
        if (ok) {
            setPSProperty(key,value);   // hundredths of a degree Celsius
            setVoltage(mv);
            setMaxCapacity(100);
            setCurrentCapacity(percent);
            setBatteryInstalled(true);
            updateStatus();
        }
        OSSafeReleaseNULL(value);
        OSSafeReleaseNULL(key);
        return ok;
    }
    void withdraw()
    {
        // A failed transfer must not leave an apparently live reading.
        static const char *const keys[]={"Temperature","Voltage","MaxCapacity",
                                         "CurrentCapacity","BatteryInstalled"};
        for (auto key : keys) {
            properties->removeObject(key);
            removeProperty(key);
        }
        terminate();
    }
};
OSDefineMetaClassAndStructors(CoralBattery,IOPMPowerSource);

// Only the startup sampler calls this, serially and outside the panel lock.
extern "C" bool coral_gauge_publish(bool valid, int temperature, unsigned mv, unsigned percent)
{
    static CoralBattery *source;
    if (source) {
        if (valid && source->sample(temperature,mv,percent)) return true;
        source->withdraw();
        OSSafeReleaseNULL(source);
        return false;
    }
    if (!valid) return false;
    IOService *platform=IOService::getPlatform();
    if (!platform) return false;
    CoralBattery *made=OSTypeAlloc(CoralBattery);
    if (!made || !made->init() || !made->sample(temperature,mv,percent) ||
        !made->attach(platform)) {
        OSSafeReleaseNULL(made);
        return false;
    }
    made->setName("CoralBattery");
    if (!made->start(platform)) {
        made->detach(platform);
        made->release();
        return false;
    }
    source=made;
    made->registerService();
    return true;
}
