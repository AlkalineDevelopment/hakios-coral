// SPDX-License-Identifier: MIT
// Beside HakiOS's camera code in cameracaptured. It tells what it does on standard
// error, which leads nowhere in a service. Here every line goes to the kernel's
// notes, where phone-usb log shows it.
#include <fcntl.h>
#include <pthread.h>
#include <string.h>
#include <unistd.h>
#include "motion_note.h"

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
    close(ends[1]);
}
