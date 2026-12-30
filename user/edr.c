// SPDX-License-Identifier: APSL-2.0
// Inserted into backboardd alone. Start libEDR's server, as CoreBrightness
// does on an iPhone once it has a display of its own. The job advertises
// com.apple.libEDR.Notification, and CoreAnimation can wait for its answer.
// Adapted from Cepheus inject.c edr_server_start, 2026-12-28, see NOTICE.md.
#include <dlfcn.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include "coral_display.h"
#if CORAL_CAMERA_LOG
#include "lines.h"
#endif

__attribute__((constructor)) static void coral_edr_start(void)
{
    if (strcmp(getprogname(),"backboardd")) return;
#if CORAL_CAMERA_LOG
    if (motion_wanted()) lines_to_notes();  // Which steps of a slow picture took the GPU how long
#endif
    void *edr=dlopen("/System/Library/PrivateFrameworks/libEDR.framework/libEDR",RTLD_NOW);
    void (*start)(void)=edr ? (void (*)(void))dlsym(edr,"EDRServerStartService") : NULL;
    void (*add)(uint32_t)=edr ? (void (*)(uint32_t))dlsym(edr,"EDRServerAddMainDisplay") : NULL;
    if (!start || !add) {
        coral_display_notify(CORAL_EDR_REJECTED);
        return;
    }
    start();
    add(1); // the display CoreAnimation's client asks about
    coral_display_notify(CORAL_EDR_STARTED);
}
