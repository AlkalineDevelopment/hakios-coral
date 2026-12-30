// SPDX-License-Identifier: MIT
// Beside HakiOS's camera code in cameracaptured. It tells what it does on standard
// error, which leads nowhere in a service. Here every line goes to the kernel's
// notes, where phone-usb log shows it.
#include <fcntl.h>
#include <pthread.h>
#include <string.h>
#include <unistd.h>
#include "hear.h"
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

static int from;
static void *lines(void *ignored)
{
    char line[400];
    size_t n=0;
    (void)ignored;
    pthread_setname_np("coral capture notes");
    for (;;) {
        ssize_t got=read(from,line+n,sizeof(line)-1-n);
        if (got<=0) return NULL;
        n+=(size_t)got;
        for (char *end;(end=memchr(line,'\n',n)) || n==sizeof(line)-1;) {
            size_t length=end ? (size_t)(end-line) : n,used=end ? length+1 : n;
            line[length]=0;
            const char *text=!strncmp(line,"hakios: ",8) ? line+8 : line;
            if (*text) motion_note("%.225s",text);
            memmove(line,line+used,n-used);
            n-=used;
        }
    }
}
__attribute__((constructor)) static void coral_capture_start(void)
{
    int ends[2];
    pthread_t thread;
    if (!motion_wanted() || access("/dev/hakios-camera",F_OK) || pipe(ends)) return;
    from=ends[0];
    // A full pipe must never hold up a picture.
    (void)fcntl(ends[1],F_SETFL,O_NONBLOCK);
    if (pthread_create(&thread,NULL,lines,NULL)) { close(ends[0]); close(ends[1]); return; }
    pthread_detach(thread);
    dup2(ends[1],STDERR_FILENO);
    hear(HEAR_ERRORS);
#if CORAL_CAMERA_LOG
    crash_watch();
#endif
    close(ends[1]);
}
