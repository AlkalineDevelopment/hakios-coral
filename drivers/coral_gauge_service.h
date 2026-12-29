// SPDX-License-Identifier: APSL-2.0
// A partial IOPMPowerSource for the live Coral gauge. Only report data we
// actually read: the gauge's current, and the cable and the charge state from
// the charger. Nothing is said about cell health or remaining runtime.
#pragma once
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/pwr_mgt/IOPMPowerSource.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSSymbol.h>

extern "C" bool coral_gauge_publish(bool valid, int temperature, unsigned mv, unsigned percent, int ma, unsigned power);

class CoralBattery : public IOPMPowerSource {
    OSDeclareDefaultStructors(CoralBattery);
public:
    void flag(const char *name, bool on)
    {
        const OSSymbol *key=OSSymbol::withCString(name);
        if (key) setPSProperty(key,on ? kOSBooleanTrue : kOSBooleanFalse);
        OSSafeReleaseNULL(key);
    }
    // Bit 0 a valid reading, bit 1 the cable, bits 8 to 10 the charger's
    // state. 1 to 4 are trickle, pre-charge, fast and taper, 5 is done.
    void power(int ma, unsigned bits, unsigned percent)
    {
        bool cable=(bits&3)==3;
        unsigned state=bits>>8&7;
        setAmperage(ma);
        setExternalConnected(cable);
        setExternalChargeCapable(cable);
        setIsCharging(cable && state>=1 && state<=4 && percent<100);
        flag("FullyCharged",cable && (state==5 || percent==100));
        flag("AppleRawExternalConnected",cable);
    }
    bool sample(int temperature, unsigned mv, unsigned percent, int ma, unsigned bits)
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
            power(ma,bits,percent);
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
                                         "CurrentCapacity","BatteryInstalled","Amperage","ExternalConnected",
                                         "ExternalChargeCapable","IsCharging","FullyCharged","AppleRawExternalConnected"};
        for (auto key : keys) {
            properties->removeObject(key);
            removeProperty(key);
        }
        terminate();
    }
};
OSDefineMetaClassAndStructors(CoralBattery,IOPMPowerSource);

// Only the startup sampler calls this, serially and outside the panel lock.
extern "C" bool coral_gauge_publish(bool valid, int temperature, unsigned mv, unsigned percent, int ma, unsigned power)
{
    static CoralBattery *source;
    if (source) {
        if (valid && source->sample(temperature,mv,percent,ma,power)) return true;
        source->withdraw();
        OSSafeReleaseNULL(source);
        return false;
    }
    if (!valid) return false;
    IOService *platform=IOService::getPlatform();
    if (!platform) return false;
    CoralBattery *made=OSTypeAlloc(CoralBattery);
    if (!made || !made->init() || !made->sample(temperature,mv,percent,ma,power) ||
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
