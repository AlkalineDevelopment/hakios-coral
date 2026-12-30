// SPDX-License-Identifier: MIT
// What a process writes to its standard error, which leads nowhere in a service or an app:
// every line of it goes to the kernel's notes, where phone-usb log shows it.
#pragma once
#include <fcntl.h>
#include <pthread.h>
#include <string.h>
#include <unistd.h>
#include "motion_note.h"

static int lines_from;
static void *lines(void *ignored)
{
    char line[400];
    size_t n=0;
    (void)ignored;
    pthread_setname_np("coral capture notes");
    for (;;) {
        ssize_t got=read(lines_from,line+n,sizeof(line)-1-n);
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
static void lines_to_notes(void)
{
    int ends[2];
    pthread_t thread;
    if (pipe(ends)) return;
    lines_from=ends[0];
    // A full pipe must never hold up a picture.
    (void)fcntl(ends[1],F_SETFL,O_NONBLOCK);
    if (pthread_create(&thread,NULL,lines,NULL)) { close(ends[0]); close(ends[1]); return; }
    pthread_detach(thread);
    dup2(ends[1],STDERR_FILENO);
    close(ends[1]);
}
