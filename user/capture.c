// SPDX-License-Identifier: MIT
// Beside HakiOS's camera code in cameracaptured. It tells what it does on standard
// error. Here every line goes to the kernel's notes (lines.h).
#include <string.h>
#include <unistd.h>
#include "hear.h"
#include "lines.h"
#if CORAL_CAMERA_LOG
#include "crash.h"
#endif
#ifdef CORAL_TUNING
#include "coral_tuning.h"       // tools/camera_tuning.py, private
#endif

// The colours of the camera whose name is in the path. Without the phone's own files: none.
const void *coral_tuning(const char *path,size_t *bytes);
const void *coral_tuning(const char *path,size_t *bytes)
{
#ifdef CORAL_TUNING
    static const struct { const char *name; const void *data; size_t bytes; } all[]={
        {"camera-imx363.",coral_tuning_imx363,sizeof(coral_tuning_imx363)},{"camera-imx481.",coral_tuning_imx481,sizeof(coral_tuning_imx481)},
        {"camera-imx520.",coral_tuning_imx520,sizeof(coral_tuning_imx520)},
    };
    for (unsigned i=0;i<sizeof(all)/sizeof(all[0]);i++) if (strstr(path,all[i].name)) { *bytes=all[i].bytes; return all[i].data; }
#endif
    (void)path;
    *bytes=0;
    return NULL;
}

#ifndef CORAL_CAMERA_GPU
#include <CoreVideo/CoreVideo.h>
#include "camera_gpu.h"
bool coral_gpu_draw(const struct isp *isp,const struct hakios_camera_frame *f,const uint8_t *raw,CVPixelBufferRef pb,bool video)
{
    (void)isp; (void)f; (void)raw; (void)pb; (void)video;
    return false;
}
void coral_gpu_wait(void) {}
bool coral_gpu_scale(CVPixelBufferRef from,CVPixelBufferRef to,const float crop[4],unsigned quarters,bool across,bool down)
{
    (void)from; (void)to; (void)crop; (void)quarters; (void)across; (void)down;
    return false;
}
#endif

__attribute__((constructor)) static void coral_capture_start(void)
{
    if (!motion_wanted() || access("/dev/hakios-camera",F_OK)) return;
    lines_to_notes();
    hear(HEAR_ERRORS);
#if CORAL_CAMERA_LOG
    crash_watch();
#endif
}
