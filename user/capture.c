// SPDX-License-Identifier: MIT
// Beside HakiOS's camera code in cameracaptured. It tells what it does on standard
// error, which leads nowhere in a service. Here every line goes to the kernel's
// notes, where phone-usb log shows it.
#include <fcntl.h>
#include <pthread.h>
#include <string.h>
#include <unistd.h>
#include "motion_note.h"
#include <stdlib.h>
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

// What iOS's own code calls an error goes the same way. The functions are in every
// iOS (libsystem_trace), only not in the SDK.
typedef struct os_log_message_s *os_log_message;
typedef void (^os_log_hook)(uint8_t type,os_log_message message);
extern os_log_hook _os_log_set_hook(uint8_t level,os_log_hook hook) __asm("_os_log_set_hook");
extern char *_os_log_copy_message_string(os_log_message message) __asm("_os_log_copy_message_string");
static void hear_errors(void)
{
    static os_log_hook before;
    before=_os_log_set_hook(0x10 /* OS_LOG_TYPE_ERROR */,^(uint8_t type,os_log_message message) {
        char *text=type>=0x10 ? _os_log_copy_message_string(message) : NULL;
        if (text && *text) motion_note("error: %.200s",text);
        free(text);
        if (before) before(type,message);
    });
}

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
            if (*text) motion_note("%.180s",text);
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
    hear_errors();
    close(ends[1]);
}
