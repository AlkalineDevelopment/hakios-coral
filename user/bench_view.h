// SPDX-License-Identifier: MIT
#pragma once
#include "../drivers/coral_bench.h"
extern struct coral_bench_report bench_report;
extern unsigned bench_error;

static void bench_row(unsigned y,uint32_t ink,const char *key,unsigned a,unsigned b,unsigned c)
{
    char line[56];
    size_t n=append(line,0,sizeof(line),key);
    const unsigned values[]={a,b,c};
    for (unsigned i=0;i<3;i++) {
        n=append(line,n,sizeof(line)," ");
        n=append_number(line,n,sizeof(line),values[i]);
    }
    line[n<sizeof(line) ? n : sizeof(line)-1]=0;
    label(surface,SIDE,y,n>25 ? 7 : 8,ink,line);
}

int show_benchmark(void)
{
    const struct coral_bench_report *r=&bench_report;
    if (!surface && !open_surface()) return false;
    unsigned phase=r->phase,adc=(unsigned)(r->skin>>60);
    uint32_t accent=bench_error || adc ? AMBER : MINT;
    fill(surface,0,0,WIDTH,HEIGHT,DARK);
    fill(surface,0,0,WIDTH,26,accent);
    fill(surface,0,HEIGHT-26,WIDTH,26,accent);
    label(surface,SIDE,205,11,MUTED,"CORAL  /  UFS");
    label(surface,SIDE,402,11,accent,bench_error ? "REPLAY STOP" :
        phase==6 ? "REPLAY PASS" : "REPLAY ACTIVE");
    bench_row(529,WHITE,"STEP ERR P",phase,bench_error,r->pages);
    fill(surface,SIDE,638,WIDTH-2*SIDE,5,accent);
    label(surface,SIDE,681,8,MINT,"CACHE  MS  FILLS  MATCH");
    static const char *names[]={"A   4M","B   1G","B   1G","A   4M"};
    unsigned us[3]={0,0,0};
    for (unsigned i=0;i<4;i++) {
        const struct coral_pass *p=&r->pass[i];
        bench_row(790+115*i,p->ok ? WHITE : MUTED,names[i],p->ms,p->fills,p->ok);
        us[0]+=p->wait_ms;
        us[1]+=p->verify_ms;
        us[2]+=p->clear_ms;
    }
    bench_row(1260,MUTED,"IO SHA CLR",us[0],us[1],us[2]);
    bench_row(1375,WHITE,"Q1 4 31",r->q[0],r->q[1],r->q[2]);
    bench_row(1490,WHITE,"FREE M MS",r->free_mib,r->allocated_mib,r->setup_ms);
    fill(surface,SIDE,1605,WIDTH-2*SIDE,5,accent);
    label(surface,SIDE,1650,8,MINT,"RAM US  ALL MOUNT WRITE");
    bench_row(1760,WHITE,"32M",r->ram_us,r->mount_us,r->writer_us);
    bench_row(1875,WHITE,"MHZ",r->mhz[0]&65535,r->mhz[1]&65535,r->mhz[2]&65535);
    bench_row(1990,MUTED,"PEAK",r->mhz[0]>>16,r->mhz[1]>>16,r->mhz[2]>>16);
    bench_row(2105,WHITE,"DIE HI BAT",r->die,r->peak,r->cell);
    bench_row(2220,WHITE,"CUT BAD Q",r->cuts,r->faults,r->q[3]);
    fill(surface,SIDE,2335,WIDTH-2*SIDE,5,accent);
    bench_row(2380,r->lmh.status==1 ? MINT : AMBER,"LMH ST IRQ",r->lmh.status,
              r->lmh.events[0],r->lmh.events[1]);
    bench_row(2490,WHITE,"SKIN",r->skin&16383,(r->skin>>14)&16383,(r->skin>>28)&65535);
    bench_row(2605,adc ? AMBER : WHITE,"ERR N CAP",adc,(r->skin>>50)&1023,(r->skin>>44)&63);
    bench_row(2715,(r->fcc>>24) ? AMBER : WHITE,"FCC MA ST E",
              (r->fcc&255)*50,(r->fcc>>8)&7,r->fcc>>24);
    label(surface,SIDE,2840,8,accent,phase==6 || bench_error ? "RETURN TO ANDROID" : "READ ONLY  /  NO IOS");
    return swap_display();
}
