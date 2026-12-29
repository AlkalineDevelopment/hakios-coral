// SPDX-License-Identifier: MIT
// The modem's device management service, played: it comes late, answers late,
// refuses, claims and does not do it, or goes. Low power counts only when the
// modem reads it back.
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef __unused
#define __unused __attribute__((unused))
#endif
#define os_atomic_load(p,order) (*(p))
#define os_atomic_inc(p,order) ((*(p))++)
#define tell printf
struct hakios_qrtr_port { int number; };
static struct hakios_qrtr_port the_port;
static uint64_t us;
static void (*heard)(void *,uint32_t,uint32_t,const void *,size_t);
static void (*served)(void *,bool,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
static struct hakios_qrtr_port *qrtr_open(void (*r)(void *,uint32_t,uint32_t,const void *,size_t),
    void (*s)(void *,bool,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t),void *c)
{ (void)c; heard=r; served=s; return &the_port; }
static int qrtr_lookup(struct hakios_qrtr_port *p,uint32_t service,uint32_t version,uint32_t instance)
{ assert(p==&the_port && service==2 && !version && !instance); return 0; }
static int qrtr_send(struct hakios_qrtr_port *,uint32_t,uint32_t,const void *,size_t);
static uint64_t now_us(void) { return us; }
static void sleep_ms(unsigned ms);

static bool modem_gave_up;
#include "../../drivers/radio/coral_dms.h"

enum model { GOOD,SETTLES,LIES,REFUSES,SILENT,LATE,ABSENT,GOES,ALREADY,SHORT,DIES };
static enum model model;
static uint32_t mode;
static unsigned sets;
static uint8_t answer[32];
static size_t bytes;
static uint64_t due;

static int qrtr_send(struct hakios_qrtr_port *p,uint32_t node,uint32_t port,const void *data,size_t n)
{
    const uint8_t *m=data;
    assert(p==&the_port && node==3 && port==77 && n>=7 && !m[0] && (m[1] || m[2]) && n==7u+m[5]+256u*m[6]);
    const unsigned message=m[3] | m[4]<<8;
    uint32_t error=0;
    if (message==0x2e) {
        // The one change that may ever be asked for is low power.
        assert(n==11 && m[7]==1 && m[8]==1 && !m[9] && m[10]==1);
        sets++;
        if (model==REFUSES || (model==SETTLES && us<4000000)) error=0x3c0001;
        else if (model!=LIES) mode=1;
    } else assert(message==0x2d && n==7);
    if (model==SILENT) return 0;
    memset(answer,0,sizeof(answer));
    answer[0]=2;
    memcpy(answer+1,m+1,4);
    if (model==LATE && us<6000000) answer[1]^=0x40;            // Some earlier question's
    answer[7]=2; answer[8]=4;
    memcpy(answer+10,&error,4);
    bytes=14;
    if (message==0x2d) { answer[14]=1; answer[15]=1; answer[17]=(uint8_t)mode; bytes=18; }
    answer[5]=(uint8_t)(bytes-7);
    if (model==SHORT) answer[8]=200;
    due=us+3000;
    return 0;
}
static void sleep_ms(unsigned ms)
{
    us+=ms*1000u;
    if (model==DIES && us>600000) modem_gave_up=true;
    if (model!=ABSENT && !dms_port_number && us>2500000 && model!=GOES) served(NULL,true,2,1,1,3,77);
    if (model==GOES && us==2500000) { served(NULL,true,2,1,1,3,77); served(NULL,false,2,1,1,3,77); }
    if (due && us>=due) {
        due=0;
        heard(NULL,3,99,answer,bytes);                          // Not from the service's port
        heard(NULL,3,77,answer,bytes);
    }
}

int main(void)
{
    static const struct { enum model m; bool ok; unsigned most; } cases[]={
        {GOOD,true,1},{SETTLES,true,9},{ALREADY,true,0},{LATE,true,9},{LIES,false,99},{REFUSES,false,99},
        {SILENT,false,99},{ABSENT,false,0},{GOES,false,0},{SHORT,false,99},{DIES,false,0}
    };
    for (unsigned i=0;i<sizeof(cases)/sizeof(*cases);i++) {
        model=cases[i].m;
        mode=model==ALREADY ? 6 : 3;
        us=due=0;
        modem_gave_up=false;
        sets=0;
        dms_node=dms_port_number=0;
        const bool ok=dms_low_power();
        assert(ok==cases[i].ok && dms_quiet==ok && sets<=cases[i].most && us<30000000);
        if (ok) assert(mode==1 || mode==6);
        if (model==DIES) assert(us<1000000);                    // No use waiting for it
    }
    assert(us<30000000);
    puts("PASS low power only when the modem reads it back");
}
