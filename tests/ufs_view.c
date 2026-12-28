// SPDX-License-Identifier: MIT
// Exercise the exact phone renderer with samples from run 88. No guest.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../loader/pixels.h"
#include "../drivers/coral_boot_log.h"
#include "../drivers/coral_tsens.h"
#include "../drivers/coral_hid_temp.h"

static uint32_t panel[WIDTH*HEIGHT], clean[WIDTH*HEIGHT];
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
#undef label

static void render(uint32_t *out,const struct coral_ufs_view *view)
{
    nboxes=0;
    // Three existing service and pin rows above the live UFS view.
    checked_label(out,SIDE,125,7,WHITE,"LB 60/60/60");
    checked_label(out,SIDE+640,125,7,WHITE,"LS 60/60/60");
    checked_label(out,SIDE,210,7,WHITE,"LD 60/60");
    checked_label(out,SIDE+640,210,7,MINT,"FT 7/0 H15");
    checked_label(out,SIDE,300,7,WHITE,"P 00000010 10000000 C03C0 LF");
    coral_draw_ufs_view(out,view);
}

int main(int argc,char **argv)
{
    const struct coral_ufs_view sample={
        .seen=15|CORAL_APPS|CORAL_SETUP_PREFS|CORAL_CURRENT_DATA,
        .jobs=8,.setup=9,.seconds=159,.beats=11,.processes=182,.springboard=31,.backboard=65,
        .temperature=coral_tsens_sample(159,28,705,643),
        .battery=(80ULL<<40)|(4366ULL<<11)|318,.peak_channel=8,.heat=11,
        .clock_mode=2,.mhz={1786u<<16|1210u,2419u<<16|1709u,2842u<<16|2131u},
        .products=0x03ff03ff03ffULL,.storage=46614,.batches=(11ULL<<32)|22594,
        .io=(40ULL<<44)|(53ULL<<36)|(48ULL<<28)|(23ULL<<20)|544,
        .sweep=(31ULL<<48)|(146ULL<<32)|(188ULL<<16)|295
    };
    struct coral_ufs_view error=sample;
    error.seen|=CORAL_BACKBOARD;
    error.battery=UINT64_MAX;
    error.sweep=UINT64_MAX;
    error.storage=UINT64_MAX;
    error.batches=UINT64_MAX;
    error.io=UINT64_MAX;
    error.clock_mode=11;
    error.springboard=error.seconds=error.processes=error.beats=UINT32_MAX;
    error.temperature=coral_tsens_sample(2,26,777,-35);
    error.jobs=3;
    struct coral_ufs_view empty={0};
    fill(panel,0,0,WIDTH,HEIGHT,DARK);
    render(panel,&sample);
    render(panel,&error);
    render(panel,&empty);
    fill(clean,0,0,WIDTH,HEIGHT,DARK);
    render(clean,&empty);
    assert(!memcmp(panel,clean,sizeof(panel)));
    error.seen=0;
    error.exit_text="BB 131071 SIG 31 NS 255";
    error.clock_mode=2;
    error.heat=error.invalid=UINT32_MAX;
    render(panel,&error);
    render(panel,&sample);
    fill(clean,0,0,WIDTH,HEIGHT,DARK);
    render(clean,&sample);
    assert(!memcmp(panel,clean,sizeof(panel)));
    if (argc==2) {
        FILE *out=fopen(argv[1],"wb");
        assert(out && fwrite(panel,1,sizeof(panel),out)==sizeof(panel) && !fclose(out));
    }
    puts("PASS live UFS layout, margins, glyphs, error fields and refresh with shorter values");
}
