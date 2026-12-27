// SPDX-License-Identifier: MIT
// coral-pages is a second static ARM64 program on our own APFS volume.
// Uses the same public Mach RPC as upstream tools/qemu-init/kernel.c.
#include <init.h>
#include "monitor.h"

enum { HOST_STATS=219, VM64=4, REV1_WORDS=38 };
struct header {
    uint32_t bits, size, remote, local, voucher, routine;
    uint64_t ndr;
};
union rpc {
    struct { struct header h; uint32_t flavor, count; } request;
    struct { struct header h; int kr; uint32_t count, words[REV1_WORDS]; } reply;
    uint8_t space[512];
};
_Static_assert(sizeof(struct header)==32,"Mach header and NDR");

static unsigned read_vm(uint32_t host, uint32_t port, struct sample *v)
{
    // COPY_SEND to the host port. MAKE_SEND_ONCE on one reusable reply port.
    const uint32_t bits=19u|(21u<<8);
    union rpc m={.request={{bits,sizeof(m.request),host,port,0,HOST_STATS,0x1000000},VM64,REV1_WORDS}};
    long ret=trap8(-47 /* mach_msg2 */,(long)&m,0x200000003ULL,
             ((uint64_t)sizeof(m.request)<<32)|bits,((uint64_t)port<<32)|host,
             ((uint64_t)HOST_STATS<<32),(uint64_t)port<<32,sizeof(m),0);
    if (ret) return 1;
    if (m.reply.kr || m.reply.h.routine!=HOST_STATS+100 ||
        m.reply.h.size<sizeof(m.reply) || m.reply.count!=REV1_WORDS) return 2;
    const uint32_t *w=m.reply.words;
    v->free=w[0]; v->active=w[1]; v->inactive=w[2]; v->wired=w[3];
    v->faults=w[12] | ((uint64_t)w[13]<<32);
    return 0;
}

static uint64_t number(const char *key)
{
    uint64_t value=0;
    size_t n=sizeof(value);
    long rc=syscall6(SYS_sysctlbyname,(long)key,(long)length(key),(long)&value,(long)&n,0,0);
    return !rc && (n==4 || n==8) ? value : 0;
}

void start(void)
{
    struct sample v={0};
    v.pid=(unsigned)syscall6(SYS_getpid,0,0,0,0,0,0);
    v.memory=number("hw.memsize");
    v.page_bytes=(uint32_t)number("hw.pagesize");
    uint32_t host=(uint32_t)trap8(-29,0,0,0,0,0,0,0,0);
    uint32_t port=(uint32_t)trap8(-26,0,0,0,0,0,0,0,0);
    if (v.pid<2 || syscall6(39,0,0,0,0,0,0)!=1) v.error=3;
    else if (!v.memory || !v.page_bytes) v.error=4;
    else if (!port || !host) v.error=5;
    for (unsigned i=1;i<=60;i++) {
        v.sequence=i;
        if (!v.error) v.error=read_vm(host,port,&v);
        // One local datagram per sample. Never wait on the display process.
        long n=syscall6(133 /* sendto */,MONITOR_FD,(long)&v,sizeof(v),0x80,0,0);
        if (n!=sizeof(v)) v.error=6;
        if (v.error || i==60) break;
        sleep_us(1000000);
    }
    syscall6(SYS_exit,v.error,0,0,0,0,0);
    __builtin_trap();
}
