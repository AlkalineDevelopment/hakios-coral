// SPDX-License-Identifier: MIT
// Private RAM file only. Two separate descriptions deliberately compete
// on the same vnode. Verify both streams, including their internal order.
#include <init.h>
#include "../drivers/coral_bench.h"
struct coral_bench_report bench_report;
unsigned bench_error;
extern int show_benchmark(void);
static const char ram_path[]="/private/var/tmp/coral-check";
static uint32_t block[1024];
enum { RECORDS=4096 };

static unsigned write_stream(unsigned stream)
{
    long fd=syscall6(SYS_open,(long)ram_path,9 /* O_APPEND | O_WRONLY */,0,0,0,0);
    if (fd<0) return 32;
    for (unsigned i=0;i<RECORDS;i++) {
        uint32_t marker=stream<<31|i;
        for (unsigned j=0;j<1024;j++) block[j]=marker^(j*2654435761u);
        if (syscall6(SYS_write,fd,(long)block,sizeof(block),0,0,0)!=sizeof(block)) return 33;
    }
    return syscall6(SYS_close,fd,0,0,0,0,0) ? 34 : 0;
}

static unsigned ram_test(void)
{
    long fd=syscall6(SYS_open,(long)ram_path,0xa01,0600,0,0,0);
    if (fd<0 || syscall6(SYS_close,fd,0,0,0,0,0)) return 30;
    int child=0,status=0;
    long pid=syscall_fork(&child);
    if (pid<0) return 31;
    unsigned rc=write_stream(child ? 1 : 0);
    if (child) {
        syscall6(SYS_exit,rc,0,0,0,0,0);
        __builtin_trap();
    }
    if (syscall6(7,pid,(long)&status,0,0,0,0)!=pid || status) return 35;
    if (rc) return rc;
    fd=syscall6(SYS_open,(long)ram_path,0,0,0,0,0);
    if (fd<0) return 36;
    unsigned next[2]={0,0};
    for (unsigned i=0;i<RECORDS*2;i++) {
        if (syscall6(SYS_read,fd,(long)block,sizeof(block),0,0,0)!=sizeof(block)) return 37;
        unsigned stream=block[0]>>31;
        if (next[stream]>=RECORDS) return 38;
        uint32_t marker=stream<<31|next[stream]++;
        for (unsigned j=0;j<1024;j++) if (block[j]!=(marker^(j*2654435761u))) return 39;
    }
    if (syscall6(SYS_read,fd,(long)block,1,0,0,0) ||
        syscall6(SYS_close,fd,0,0,0,0,0) || syscall6(10,(long)ram_path,0,0,0,0,0)) return 40;
    return 0;
}

unsigned run_benchmark(void)
{
    const char *key="kern.hakios.coral_bench";
    if (!show_benchmark()) return 41;
    for (unsigned step=1;step<=6;step++) {
        size_t n=sizeof(bench_report);
        long rc=syscall6(SYS_sysctlbyname,(long)key,(long)length(key),(long)&bench_report,
                         (long)&n,(long)&step,sizeof(step));
        if (rc) return bench_error=200+(unsigned)-rc;
        if (n!=sizeof(bench_report) || bench_report.phase!=step) return bench_error=42;
        if (bench_report.error) return bench_error=bench_report.error;
        if (step==1) {
            bench_error=ram_test();
            if (bench_error) return bench_error;
        } else if (!show_benchmark()) return bench_error=43;
    }
    return 0;
}
