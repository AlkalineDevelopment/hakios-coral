// SPDX-License-Identifier: MIT
// Draw the boot and end reports with plain, empty and extreme values. Every
// line must stay on the panel, clear of the others and inside the font.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../loader/pixels.h"
#include "../user/coral_host.h"
#include "../drivers/coral_boot_log.h"
#include "../drivers/coral_tsens.h"
#include "../drivers/coral_hid_temp.h"

static uint32_t panel[WIDTH*HEIGHT],clean[WIDTH*HEIGHT];
struct box { unsigned x,y,end,bottom; };
static struct box boxes[96];
static unsigned nboxes;
static void checked_label(volatile uint32_t *fb,unsigned x,unsigned y,unsigned size,
                          uint32_t ink,const char *text)
{
    assert(*text && size && nboxes<sizeof(boxes)/sizeof(*boxes));
    for (const char *p=text;*p;++p) {
        unsigned ch=(unsigned char)*p;
        assert(ch<sizeof(font)/sizeof(*font) && (ch==' ' || memcmp(font[ch],(char[5]){0},5)));
    }
    struct box b={x,y,x+(6*(unsigned)strlen(text)-1)*size,y+7*size};
    assert(b.end<=WIDTH-SIDE && x>=SIDE && b.bottom<=HEIGHT);
    for (unsigned i=0;i<nboxes;i++) {
        struct box a=boxes[i];
        assert(a.end<=b.x || b.end<=a.x || a.bottom<=b.y || b.bottom<=a.y);
    }
    boxes[nboxes++]=b;
    label(fb,x,y,size,ink,text);
}

#define label checked_label
#include "../drivers/coral_ufs_view.h"
#include "../drivers/coral_bar.h"
#include "../drivers/coral_return_view.h"
#undef label

static void check_end(void)
{
    static const char dm[]="BLS CB_DM_SI watchdog: other";
    uint64_t longest=coral_exit_record(99999,255,32,0,dm,sizeof(dm),CORAL_EXIT_TIME_MAX);
    struct coral_end_view none={.reason="XNU RETURN"};
    coral_end_detail(&none,NULL,NULL,0,0,0);
    nboxes=0;
    coral_draw_end_view(panel,&none);
    // Deliberately extreme field widths, multiple simultaneous reasons,
    // the full sensor bit set and a long valid task and source name.
    struct coral_end_view v={
        .reason="PANIC WD THERMAL",.sb_first=longest,.sb_last=longest,.trace=true,
        .missing=UINT64_MAX,.display={UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX},.plugins=8191,.wrappers=UINT32_MAX,
        .failures=UINT32_MAX,.swaps=UINT32_MAX,.products0=UINT64_MAX,
        .tm_first=longest,.tm_last=longest,.dm_last=longest,.pl_failed=longest,
        .u={.seen=UINT32_MAX,.jobs=UINT32_MAX,.seconds=UINT32_MAX,.beats=UINT32_MAX,
            .springboard=99999,.backboard=99999,.vnodes=UINT32_MAX,.vnode_target=UINT32_MAX,
            .temperature=coral_tsens_sample(911,28,768,-121),.battery=UINT64_MAX,.clock_mode=2,
            .io=UINT64_MAX,.storage=UINT64_MAX,.sweep=UINT64_MAX,.batches=UINT64_MAX,
            .products=UINT64_MAX,.health={.dm_exits=UINT32_MAX,.thermal=99999,.tm_exits=UINT32_MAX}}
    };
    for (unsigned i=0;i<CORAL_EXIT_SERVICES;i++) v.other[i]=(99999u<<13)|(31u<<8)|255;
    static const char report[]="panic(cpu 0): test @long_source_file_name.cpp:12345\n"
        "Panicked task 0x1234: 23 threads: pid 123456: LONG_PROCESS_123\n";
    struct coral_return_info info={.caller=100+64*1024*1024,.used=512*1024,.text=sizeof(report),.panic=true};
    coral_end_detail(&v,report,&info,100,UINTPTR_MAX,0);
    nboxes=0;
    coral_draw_end_view(panel,&v);
    assert(nboxes>20);
}

static void render(uint32_t *out,const struct coral_ufs_view *view)
{
    nboxes=0;
    fill(out,SIDE,125,WIDTH-2*SIDE,170,DARK);
    fill(out,SIDE,300,WIDTH-2*SIDE,62,DARK);
    if (!view->vnode_target) checked_label(out,SIDE,210,7,WHITE,"LD 60/60");
    checked_label(out,SIDE+640,210,7,MINT,"FT 7/0 H15");
    if (!view->health.tm_exits && !view->health.dm_kill)
        checked_label(out,SIDE,300,7,WHITE,"P 00000010 10000000 C03C0 LF");
    coral_draw_ufs_view(out,view);
}

int main(void)
{
    uint8_t id[16]={0,1,2,3,4,5,0x56,7,0x88,9,0xaa,0xbb,0xcc,0xdd,0xee,0xff};
    char host[37];
    assert(coral_host_string(id,host) && !strcmp(host,"00010203-0405-5607-8809-AABBCCDDEEFF"));
    id[8]=0xc0;
    assert(!coral_host_string(id,host) && !host[0]);
    check_end();
    memset(panel,0,sizeof(panel));
    const struct coral_ufs_view sample={
        .seen=15|CORAL_APPS|CORAL_SETUP_PREFS|CORAL_CURRENT_DATA,
        .jobs=8,.setup=9,.seconds=159,.beats=11,.processes=182,.springboard=31,.backboard=65,
        .vnodes=27519,.vnode_target=32768,
        .temperature=coral_tsens_sample(159,28,705,643),
        .battery=(80ULL<<40)|(4366ULL<<11)|318,.peak_channel=8,.heat=11,
        .clock_mode=2,.mhz={1786u<<16|1210u,2419u<<16|1709u,2842u<<16|2131u},
        .products=0x03ff03ff03ffULL,.storage=46614,.batches=(11ULL<<32)|22594,
        .io=(40ULL<<44)|(53ULL<<36)|(48ULL<<28)|(23ULL<<20)|544,
        .sweep=(31ULL<<48)|(146ULL<<32)|(188ULL<<16)|295
    };
    struct coral_ufs_view empty={0},wide=sample;
    wide.seen|=CORAL_BACKBOARD|CORAL_HOST_MISSING;
    wide.battery=wide.sweep=wide.storage=wide.batches=wide.io=wide.link=UINT64_MAX;
    wide.clock_mode=11;
    wide.springboard=wide.seconds=wide.processes=wide.beats=UINT32_MAX;
    wide.temperature=coral_tsens_sample(2,26,777,-35);
    wide.jobs=3;
    wide.lmh=(struct coral_lmh_report){.status=CORAL_LMH_COMMAND,.error=-4};
    wide.health=(struct coral_service_health){.thermal=65432,.migrator=65431,
        .tm_exits=1,.dm_exits=55,.dm_status=256|9,.age=UINT32_MAX,.errors=10,
        .reason=CORAL_WHY_MISSING,.missing=CORAL_SENSOR_FIELD|63};
    // Longer text must leave nothing behind when shorter text follows.
    fill(panel,0,0,WIDTH,HEIGHT,DARK);
    render(panel,&wide);
    render(panel,&empty);
    fill(clean,0,0,WIDTH,HEIGHT,DARK);
    render(clean,&empty);
    assert(!memcmp(panel,clean,sizeof(panel)));
    render(panel,&wide);
    render(panel,&sample);
    fill(clean,0,0,WIDTH,HEIGHT,DARK);
    render(clean,&sample);
    assert(!memcmp(panel,clean,sizeof(panel)));
    puts("PASS boot and end reports stay on the panel");
}
