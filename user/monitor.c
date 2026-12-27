// SPDX-License-Identifier: MIT
// PID 1 launches one open program from the original, RAM-backed boot volume.
#include <init.h>
#include "navigation.h"
#include "volumes.h"
#include "../drivers/coral_report.h"

static int start_service(struct monitor *s)
{
    int pair[2]={-1,-1}, pid=0;
    char *args[]={"/private/preboot/sbin/coral-pages",NULL}, *env[]={NULL};
    long err=syscall6(135 /* socketpair */,1 /* AF_LOCAL */,2 /* SOCK_DGRAM */,0,(long)pair,0,0);
    if (err) { s->fault=1; s->transport=(unsigned)-err; return -1; }
    if (pair[0]==MONITOR_FD || pair[1]==MONITOR_FD ||
        syscall6(90 /* dup2 */,pair[1],MONITOR_FD,0,0,0,0)!=MONITOR_FD) {
        s->fault=2;
    } else {
        // The child inherits only the sending end of its local channel.
        err=syscall6(92 /* fcntl */,pair[0],2 /* F_SETFD */,1,0,0,0);
        syscall6(SYS_close,pair[1],0,0,0,0,0);
        pair[1]=-1;
        if (!err) err=syscall6(244 /* posix_spawn */,(long)&pid,(long)args[0],0,(long)args,(long)env,0);
        syscall6(SYS_close,MONITOR_FD,0,0,0,0,0);
        if (err || pid<=1) { s->fault=3; s->transport=err<0 ? (unsigned)-err : 0; }
        else {
            s->service=(unsigned)pid;
            return pair[0];
        }
    }
    if (pair[1]>=0) syscall6(SYS_close,pair[1],0,0,0,0,0);
    syscall6(SYS_close,pair[0],0,0,0,0,0);
    return -1;
}

static bool receive_sample(struct monitor *s, int fd)
{
    struct sample v={0};
    long n=syscall6(29 /* recvfrom */,fd,(long)&v,sizeof(v),0x80 /* MSG_DONTWAIT */,0,0);
    if (n==-35 || n==-4) return false;
    if (n!=sizeof(v) || !accept_sample(s,&v)) {
        s->fault=4;
        s->transport=n<0 ? (unsigned)-n : v.error;
        return true;
    }
    return true;
}

static void observe_exit(struct monitor *s)
{
    int status=0;
    long p=syscall6(7 /* wait4 */,s->service,(long)&status,1,0,0,0);
    if (!p || p==-4) return;
    s->released=true;
    s->child_exit=p<0 ? (unsigned)-p : (unsigned)status;
    if (p!=s->service || status || s->records!=60) {
        if (!s->fault) s->fault=5;
    }
}

static void report(const struct monitor *s)
{
    say("\nCORAL MONITOR pid="); say_number(s->service);
    say(" samples="); say_number(s->records);
    say(" memory="); say_number(s->vm.memory>>20);
    say(" page="); say_number(s->vm.page_bytes);
    say(" wired="); say_number(s->vm.wired);
    say(" fault="); say_number(s->fault);
    say(" ipc="); say_number(s->transport);
    say(" views="); say_number(s->visits);
    say(" input="); say_number(s->inputs);
    say(" touch="); say_number(s->touch_error);
    say(" released="); say_number(s->released);
    say(" status="); say_number(s->child_exit); say("\n");
}

static bool read_input(struct monitor *s,int fd)
{
    struct hakios_touch batch[32];
    long n=syscall6(SYS_read,fd,(long)batch,sizeof(batch),0,0,0);
    if (n==-35 || n==-4) return false;
    if (n<=0 || n>(long)sizeof(batch) || n%sizeof(*batch)) {
        s->touch_error=n<0 ? (unsigned)-n : 100;
        return true;
    }
    bool change=false;
    for (unsigned i=0;i<n/sizeof(*batch);++i) change|=navigate(s,&batch[i]);
    return change;
}

int run_monitor(const struct volume_result *v)
{
    static struct monitor s;
    int64_t start=now_us(), deadline=start+MONITOR_SECONDS*1000000LL;
    int channel=start_service(&s);
    int input=(int)syscall6(SYS_open,(long)HAKIOS_TOUCH_DEVICE,4 /* O_NONBLOCK */,0,0,0,0);
    if (input<0) s.touch_error=(unsigned)-input;
    visit(&s,SUMMARY);
    // Keep the verified mount report visible briefly, regardless of input.
    sleep_us(3000000);
    for (unsigned tick=0; tick<4000; ++tick) {
        int64_t left=deadline-now_us();
        if (left<=0) break;
        unsigned seconds=(unsigned)((left+999999)/1000000);
        bool change=s.seconds!=seconds;
        s.seconds=seconds;
        if (!s.fault && !s.released && channel>=0) {
            for (unsigned i=0;i<8 && !s.fault;++i) {
                if (!receive_sample(&s,channel)) break;
                change=true;
                if (s.records==1) report(&s);
            }
        }
        if (s.service>1 && !s.released) {
            observe_exit(&s);
            if (s.released) change=true;
        }
        if (!s.touch_error) change|=read_input(&s,input);
        if (!s.inputs) {
            // One unattended tour. A gesture or volume button holds the selected view.
            unsigned elapsed=MONITOR_SECONDS-seconds;
            visit(&s,elapsed<16 ? SUMMARY : elapsed<30 ? MEMORY : elapsed<44 ? FILES : SUMMARY);
        }
        if (change && !draw_monitor(v,&s)) { s.fault=7; break; }
        sleep_us(25000);
    }
    if (channel>=0) syscall6(SYS_close,channel,0,0,0,0,0);
    if (input>=0) syscall6(SYS_close,input,0,0,0,0,0);
    report(&s);
    return s.released && !s.fault && s.records==60 && !s.child_exit;
}
