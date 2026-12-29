// SPDX-License-Identifier: APSL-2.0
// One answer for the first stage, exec and the inserted libraries: does a
// program started now find a Metal plug-in? The names on IOAcceleratorES are
// the only state. The GPU driver sets them after its test and can take them
// away. The first process can take them away too, but never set them.
#pragma once
#include <sys/sysctl.h>

static IOService *coral_accelerator;
extern "C" bool coral_metal_named(void);

static void coral_metal_service(IOService *accelerator)
{
    accelerator->retain();
    __atomic_store_n(&coral_accelerator,accelerator,__ATOMIC_RELEASE);
}

extern "C" bool coral_metal_named(void)
{
    IOService *service=__atomic_load_n(&coral_accelerator,__ATOMIC_ACQUIRE);
    OSObject *value=service ? service->copyProperty("MetalPluginName") : NULL;
    OSString *name=OSDynamicCast(OSString,value);
    bool found=name && name->isEqualTo("HakiosMetal");
    OSSafeReleaseNULL(value);
    return found;
}

static int coral_metal_state SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp,arg1,arg2)
    int value=coral_metal_named(),changed=0;
    int error=sysctl_io_number(req,value,sizeof(value),&value,&changed);
    if (error || !changed) return error;
    IOService *service=__atomic_load_n(&coral_accelerator,__ATOMIC_ACQUIRE);
    if (value || !service) return EINVAL;
    service->removeProperty("MetalPluginName");
    service->removeProperty("MetalPluginClassName");
    return 0;
}
SYSCTL_DECL(_kern_hakios);
SYSCTL_PROC(_kern_hakios, OID_AUTO, coral_metal, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED,
    NULL,0,coral_metal_state,"I","Coral Metal plug-in named, write 0 to withdraw it");
