// SPDX-License-Identifier: APSL-2.0
// Read-only interface for the stock launchd cache loader. Adapted from
// Cepheus MiniAMFICache.cpp for Coral's verified UFS root, see NOTICE.md.
// Included only by GenericARMPE.cpp, with the software watchdog definitions.
#pragma once
#include "coral_ufs_profile.h"
#if CORAL_DSU
#include <libkern/crypto/sha2.h>
#include <sys/fcntl.h>
#include <sys/mount.h>
#include <sys/vnode.h>
#include "coral_job_cache.h"

namespace CoralJobs {
static unsigned state;
static void report(unsigned code) { __atomic_store_n(&state,code,__ATOMIC_RELEASE); }

static bool entitled(task_t caller)
{
    if (!caller || IOUserClient::clientHasPrivilege(caller,kIOClientPrivilegeAdministrator)!=kIOReturnSuccess)
        return false;
    OSObject *right=IOUserClient::copyClientEntitlement(caller,"com.apple.private.amfi.can-check-trust-cache");
    bool ok=right==kOSBooleanTrue;
    OSSafeReleaseNULL(right);
    return ok;
}

static bool rootFile(vnode_t vp,vfs_context_t ctx,size_t bytes)
{
    if (!vnode_isreg(vp) || !vnode_vfsisrdonly(vp) || !(vfs_flags(vnode_mount(vp))&MNT_ROOTFS))
        return false;
    struct vnode_attr a;
    VATTR_INIT(&a);
    VATTR_WANTED(&a,va_data_size);
    return !vnode_getattr(vp,&a,ctx) && VATTR_IS_SUPPORTED(&a,va_data_size) && a.va_data_size==bytes;
}

static bool readExact(vnode_t vp,vfs_context_t ctx,size_t pos,uint8_t *out,size_t n)
{
    int remaining=0;
    return !vn_rdwr(UIO_READ,vp,reinterpret_cast<char *>(out),static_cast<int>(n),pos,UIO_SYSSPACE,0,
                    vfs_context_ucred(ctx),&remaining,vfs_context_proc(ctx)) && !remaining;
}

static void digest(const uint8_t *data,size_t bytes,uint8_t out[32])
{
    SHA256_CTX context;
    SHA256_Init(&context);
    SHA256_Update(&context,data,bytes);
    SHA256_Final(out,&context);
}

static bool verifyRoot()
{
    vfs_context_t ctx=vfs_context_kernel();
    vnode_t job,sig;
    const int flags=VNODE_LOOKUP_NOFOLLOW_ANY;
    report(5);
    if (vnode_open("/System/Library/xpc/launchd.plist",FREAD,0,flags,&job,ctx)) return false;
    bool pass=false;
    if (!vnode_open("/System/Library/xpc/launchd.plist.sig",FREAD,0,flags,&sig,ctx)) {
        report(6);
        if (vnode_mount(job)==vnode_mount(sig) && rootFile(job,ctx,jobSize) && rootFile(sig,ctx,sigSize)) {
            report(7);
            auto *data=static_cast<uint8_t *>(IOMallocData(sigSize+pageBytes));
            if (data) {
                pass=readExact(sig,ctx,0,data,sigSize) &&
                    validate(data,sigSize,jobSize,data+sigSize,
                        [job,ctx](size_t start,uint8_t *out,size_t n) {
                            return readExact(job,ctx,start,out,n);
                        },digest);
                IOFreeData(data,sigSize+pageBytes);
            }
        }
        vnode_close(sig,FREAD,ctx);
    }
    vnode_close(job,FREAD,ctx);
    return pass;
}
}

extern "C" unsigned coral_job_state(void);
extern "C" unsigned coral_job_state(void)
{
    return __atomic_load_n(&CoralJobs::state,__ATOMIC_ACQUIRE);
}

class AppleMobileFileIntegrity : public IOService {
    OSDeclareDefaultStructors(AppleMobileFileIntegrity);
public:
    bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
};

class AppleMobileFileIntegrityUserClient : public IOUserClient {
    OSDeclareDefaultStructors(AppleMobileFileIntegrityUserClient);
public:
    bool initWithTask(task_t owner,void *security,UInt32 type) APPLE_KEXT_OVERRIDE;
    IOReturn clientClose() APPLE_KEXT_OVERRIDE;
    IOReturn externalMethod(uint32_t selector,IOExternalMethodArguments *args,
        IOExternalMethodDispatch *,OSObject *,void *) APPLE_KEXT_OVERRIDE;
};

OSDefineMetaClassAndStructors(AppleMobileFileIntegrity,IOService);
OSDefineMetaClassAndStructors(AppleMobileFileIntegrityUserClient,IOUserClient);

bool AppleMobileFileIntegrity::start(IOService *provider)
{
    if (!IOService::start(provider) ||
        !setProperty(kIOUserClientClassKey,"AppleMobileFileIntegrityUserClient")) return false;
    CoralJobs::report(1);
    registerService();
    return true;
}

bool AppleMobileFileIntegrityUserClient::initWithTask(task_t owner,void *security,UInt32 type)
{
    if (type || !CoralJobs::entitled(owner)) return false;
    return IOUserClient::initWithTask(owner,security,type);
}

IOReturn AppleMobileFileIntegrityUserClient::clientClose()
{
    terminate();
    return kIOReturnSuccess;
}

IOReturn AppleMobileFileIntegrityUserClient::externalMethod(uint32_t selector,IOExternalMethodArguments *a,
    IOExternalMethodDispatch *,OSObject *,void *)
{
    if (selector!=6) return kIOReturnUnsupported;
    if (!CoralJobs::entitled(current_task())) return kIOReturnNotPrivileged;
    if (!a || a->scalarInputCount!=1 || !a->scalarInput || a->scalarInput[0]!=1 ||
        a->scalarOutputCount || a->structureInputDescriptor || a->structureOutputDescriptor ||
        a->structureOutputSize || !a->structureInput || a->structureInputSize!=CoralJobs::querySize)
        return kIOReturnBadArgument;
    if (!CoralJobs::matches(a->structureInput,a->structureInputSize) || !CoralJobs::verifyRoot())
        return kIOReturnNotFound;
    CoralJobs::report(8);
    return kIOReturnSuccess;
}

static void coral_job_start(void)
{
    // The direct kernel also serves the short mount diagnostic. Only
    // the supervised startup stage can request this single-entry service.
    uint32_t dsu=0, seconds=0;
    const struct hakios_board *board=hakios_board();
    if (!board || strcmp(board->name,"coral") || strcmp(board->soc,"sm8150") ||
        !PE_parse_boot_argn("coral_dsu",&dsu,sizeof(dsu)) || dsu!=1 ||
        !PE_parse_boot_argn("coral_reset_after",&seconds,sizeof(seconds)) || seconds) return;
    IOService *parent=IOService::getResourceService();
    if (!parent || !coral_publish_watch_service(OSTypeAlloc(AppleMobileFileIntegrity),parent))
        printf("CORAL job cache service unavailable\n");
}
#else
static void coral_job_start(void) {}
#endif
