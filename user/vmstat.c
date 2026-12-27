// SPDX-License-Identifier: MIT
// Keep our timed PID 1 alive while a single stock arm64e child runs from APFS.
#include <init.h>
#include "volumes.h"

static char output[4096];

static int has_line(const char *key, unsigned n)
{
    size_t size=length(key);
    for (unsigned i=0;i+size<=n;i++)
        if ((!i || output[i-1]=='\n') && bytes_same(output+i,key,size)) return 1;
    return 0;
}

static void close_fd(int fd)
{
    syscall6(SYS_close,fd,0,0,0,0,0);
}

int run_vmstat(struct volume_result *v)
{
    int pipefd[2], pid=0, status=0;
    char *argv[]={"/usr/bin/vm_stat",NULL};
    char *env[]={"PATH=/usr/bin:/bin:/usr/sbin:/sbin","LC_ALL=C",NULL};
    say("CORAL REQUEST /usr/bin/vm_stat\n");
    // Reserve standard descriptors before allocating the pipe. The initial
    // console can be fd 0. Restore stdout before writing any diagnostic.
    if (console<0) return 1;
    for (int i=0;i<3;i++)
        if (i!=console && syscall6(90 /* dup2 */,console,i,0,0,0,0)!=i) return 1;
    if (syscall_pipe(pipefd)) return 2;
    int rd=pipefd[0], wr=pipefd[1];
    if (syscall6(92 /* fcntl */,rd,2 /* F_SETFD */,1,0,0,0) ||
        syscall6(92,rd,4 /* F_SETFL */,4 /* O_NONBLOCK */,0,0,0) ||
        syscall6(90,wr,1,0,0,0,0)!=1) {
        close_fd(rd);
        close_fd(wr);
        return 3;
    }
    close_fd(wr);
    long err=syscall6(244 /* posix_spawn */,(long)&pid,(long)argv[0],0,(long)argv,(long)env,0);
    long restored=syscall6(90,2,1,0,0,0,0);
    if (err || pid<=1 || restored!=1) {
        close_fd(rd);
        return 4;
    }
    v->pid=(unsigned)pid;
    unsigned n=0;
    int eof=0, reaped=0, fault=0;
    for (unsigned tick=0;tick<1500 && !(eof && reaped);++tick) {
        if (!eof) {
            if (n==sizeof(output)) { fault=5; break; }
            long count=syscall6(SYS_read,rd,(long)(output+n),sizeof(output)-n,0,0,0);
            if (count>0) n+=(unsigned)count;
            else if (!count) eof=1;
            else if (count!=-35 && count!=-4) { fault=6; break; }
        }
        if (!reaped) {
            long p=syscall6(7 /* wait4 */,pid,(long)&status,1 /* WNOHANG */,0,0,0);
            if (p==pid) reaped=1;
            else if (p && p!=-4) { fault=7; break; }
        }
        if (!(eof && reaped)) sleep_us(20000);
    }
    close_fd(rd);
    if (!reaped && !fault) {
        syscall6(37 /* kill */,pid,9,0,0,0,0);
        fault=8;
    }
    v->child_status=(unsigned)status;
    v->page_bytes=has_line("Mach Virtual Memory Statistics: (page size of 16384 bytes)",n) ? 16384 : 0;
    v->fields=has_line("Pages free:",n)+has_line("Pages active:",n)+has_line("Pages wired down:",n);
    say("\nCORAL VMSTAT pid="); say_number(v->pid);
    say(" reaped="); say_number(reaped);
    say(" status="); say_number(v->child_status);
    say(" page="); say_number(v->page_bytes);
    say(" fields="); say_number(v->fields);
    say(" bytes="); say_number(n); say("\n");
    if (fault) return fault;
    if (!eof || !reaped || status) return 9;
    if (!v->page_bytes || v->fields!=3) return 10;
    return 0;
}
