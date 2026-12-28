// SPDX-License-Identifier: MIT
// Exercise the exact phone renderer with samples from run 88. No guest.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../loader/pixels.h"
#include "../user/coral_host.h"
#include "../drivers/coral_boot_log.h"
#include "../drivers/coral_tsens.h"
#include "../drivers/coral_hid_temp.h"

static uint32_t panel[WIDTH*HEIGHT], clean[WIDTH*HEIGHT];
struct box { unsigned x,y,end,bottom; };
static struct box boxes[96];
static unsigned nboxes;
static unsigned warnings;
static unsigned arm_labels;
static void checked_label(volatile uint32_t *fb,unsigned x,unsigned y,unsigned size,
                          uint32_t ink,const char *text)
{
    assert(*text && size && nboxes<sizeof(boxes)/sizeof(*boxes));
    if (y==949 && ink==AMBER) {
        assert(x==SIDE && size>=8);
        warnings++;
    }
    if (y==2745 && !strcmp(text,"SHA ARM 100%")) {
        assert(size==8);
        ++arm_labels;
    }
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

static void check_return(void)
{
    struct coral_sb_exits exits={0};
    struct coral_return_info info={.caller=100+64*1024*1024,.used=512*1024,.text=256*1024,.panic=true};
    char line[32];
    const char dm[]="BLS CB_DM watchdog: OSDI:private";
    const char si[]="BLS CB_DM_SI watchdog: other";
    const char unrelated[]="other\nBLS CB_DM watchdog: unrelated";
    nboxes=0;
    coral_return_rows(panel,&info,100,UINTPTR_MAX,&exits,0,0,0);
    assert(nboxes==3);
    coral_save_sb_exit(&exits,0,265,32,0,dm,sizeof(dm));
    coral_save_sb_exit(&exits,100000,0,32,0,dm,sizeof(dm));
    coral_save_sb_exit(&exits,31,512,32,0,dm,sizeof(dm));
    assert(!exits.first && !exits.last);
    coral_save_sb_exit(&exits,31,262,32,0,dm,sizeof(dm));
    assert(exits.first==exits.last);
    coral_sb_line(line,exits.first);
    assert(!strcmp(line,"SB31 S6 N32 CB DM"));
    coral_save_sb_exit(&exits,2875,265,20,0,dm,sizeof(dm));
    coral_sb_line(line,exits.last);
    assert(!strcmp(line,"SB2875 S9 N20"));
    coral_save_sb_exit(&exits,2875,262,32,0,unrelated,sizeof(unrelated));
    coral_sb_line(line,exits.last);
    assert(!strcmp(line,"SB2875 S6 N32 BLS"));
    coral_save_sb_exit(&exits,2875,262,32,0,dm,8);
    coral_sb_line(line,exits.last);
    assert(!strcmp(line,"SB2875 S6 N32 BLS"));
    coral_save_sb_exit(&exits,2875,265,1,3,NULL,0);
    coral_sb_line(line,exits.last);
    assert(!strcmp(line,"SB2875 S9 N1 J3"));
    coral_save_sb_exit(&exits,2875,0,0,0,NULL,0);
    coral_sb_line(line,exits.last);
    assert(!strcmp(line,"SB2875 R0 N0"));
    coral_save_sb_exit(&exits,99999,255,32,0,si,sizeof(si));
    coral_sb_line(line,exits.last);
    assert(!strcmp(line,"SB99999 R255 N32 CB DM SI"));
    coral_sb_line(line,exits.first);
    assert(!strcmp(line,"SB31 S6 N32 CB DM"));
    nboxes=0;
    coral_return_rows(panel,&info,100,UINTPTR_MAX,&exits,UINT32_MAX,UINT32_MAX,UINT32_MAX);
    assert(nboxes==4);
    coral_display_line(line,UINT32_MAX);
    assert(!strcmp(line,"BL I255 X255 R255 D255"));
    checked_label(panel,SIDE,1220,8,WHITE,line);
    for (unsigned i=0;i<nboxes;++i) assert(boxes[i].y>=600 && boxes[i].bottom<1280);
    info=(struct coral_return_info){0};
    nboxes=0;
    coral_return_rows(panel,&info,0,0,&exits,0,2,0);
    assert(nboxes==4);
    memset(panel,0,sizeof(panel));
}

static void check_progress(void)
{
    struct coral_bar_sample s={.seconds=169,.beats=3,.swaps=12,.sb=31,.bb=65,.tm=61,
        .dm=146,.disk=30336,.io=452,.helpers=1,.plugins=2,.exits=10};
    struct coral_bar_text text={0};
    coral_bar_format(&text,&s);
    assert(!text.alert && !strcmp(text.row[0],"XNU 169S WD3 F12"));
    assert(!strcmp(text.row[1],"SB31 BB65 TM61") && !strcmp(text.row[2],"DM 146 X0 H1"));
    assert(!strcmp(text.row[3],"PL 2 X10 BAD 0") && !strcmp(text.row[4],"UFS 30336 E0 45.2S"));
    assert(coral_plugin_task("com.apple.migrationpluginwrapper"));
    assert(!coral_plugin_task(NULL) && !coral_plugin_task("com.apple.migrationpluginwrapper2"));
    assert(!coral_plugin_task("com.apple.datamigrator"));
    nboxes=0;
    assert(!coral_bar_draw(panel,&text) && !nboxes);
    fill(clean,278,1569,884,12,0xff4d4d4du);
    for (unsigned i=0;i<=884;i++) {
        clean[1575*WIDTH+278+(i ? i-1:0)]=i ? 0xffffffff : 0xff4d4d4du;
        assert(coral_bar_visible(clean));
    }
    // A colored element, a thick band or a separate object is a different
    // screen. Stop before writing any glyphs on an unrecognized frame.
    memcpy(panel,clean,sizeof(panel));
    panel[1575*WIDTH+720]=MINT;
    assert(!coral_bar_draw(panel,&text) && !nboxes);
    panel[1575*WIDTH+720]=0xffffffff;
    panel[1560*WIDTH+720]=WHITE;
    assert(!coral_bar_draw(panel,&text) && !nboxes);
    panel[1560*WIDTH+720]=0;
    panel[200*WIDTH+120]=MINT;
    assert(!coral_bar_draw(panel,&text) && !nboxes);
    panel[200*WIDTH+120]=0;
    assert(coral_bar_draw(panel,&text) && nboxes==5);
    assert(!memcmp(panel,clean,650*PITCH));
    assert(!memcmp(panel+1066*WIDTH,clean+1066*WIDTH,(HEIGHT-1066)*PITCH));
    for (unsigned i=0;i<nboxes;i++) assert(boxes[i].y>=650 && boxes[i].bottom<=1066);
    assert(coral_boot_event_for("CORAL DISPLAY PROFILE PASS")==CORAL_DISPLAY_CONFIGURED);
    assert(!coral_boot_event_for("CORAL DISPLAY PROFILE PASS?"));
    s.display_enabled=true;
    coral_bar_format(&text,&s);
    assert(!strcmp(text.row[5],"BL I0 X0 R0 D0"));
    assert(!coral_display_record(&s.display,UINT32_MAX));
    assert(!coral_display_record(&s.display,CORAL_BL_COUNT));
    assert(coral_display_record(&s.display,CORAL_BL_INSTALLED));
    for (unsigned i=0;i<260;++i) assert(coral_display_record(&s.display,CORAL_BL_REQUEST));
    assert(coral_display_record(&s.display,CORAL_BL_DONE));
    coral_bar_format(&text,&s);
    assert(!strcmp(text.row[5],"BL I1 X0 R255 D1"));
    // Each presentation starts from a fresh compositor surface, never
    // the previous frame with the trace overlaid.
    memcpy(panel,clean,sizeof(panel));
    nboxes=0;
    assert(coral_bar_draw(panel,&text) && nboxes==6);
    assert(!memcmp(panel+1190*WIDTH,clean+1190*WIDTH,(HEIGHT-1190)*PITCH));
    memcpy(panel,clean,sizeof(panel));
    s.dm_exits=1;
    s.dm_status=256|9;
    coral_bar_format(&text,&s);
    assert(text.alert && !strcmp(text.row[2],"DM 146 X1 S9 H1"));
    s.dm_status=0;
    coral_bar_format(&text,&s);
    assert(!text.alert && !strcmp(text.row[2],"DM 146 X1 R0 H1"));
    s.failures=1;
    coral_bar_format(&text,&s);
    assert(text.alert && !strcmp(text.row[3],"PL 2 X10 BAD 1"));
    s.failures=0;
    struct coral_migration_trace t={0};
    assert(coral_migration_role("com.apple.datamigrator")==CORAL_DM);
    assert(coral_migration_role("datamigratorhelper")==CORAL_OTHER);
    coral_migration_request(&t,25,coral_migration_actor("launchd"),1);
    coral_migration_commit(&t,CORAL_DM,25,134,2,UINT64_MAX);
    assert(!(t.first[CORAL_DM]>>49));
    coral_migration_request(&t,26,coral_migration_actor("watchdogd"),86);
    coral_migration_commit(&t,CORAL_DM,26,492,20,0);
    coral_migration_request(&t,28,coral_migration_actor("com.apple.datamigrator"),134);
    coral_migration_commit(&t,CORAL_PL,28,177,2,0);
    s.dm_kill=t.first[CORAL_DM];
    s.pl_kill=t.first[CORAL_PL];
    coral_bar_format(&text,&s);
    assert(!strcmp(text.row[5],"DM134 S9 N2 LD1"));
    assert(!strcmp(text.row[6],"PL177 S9 N2 DM134"));
    memcpy(panel,clean,sizeof(panel));
    nboxes=0;
    assert(coral_bar_draw(panel,&text) && nboxes==7);
    assert(!memcmp(panel+1250*WIDTH,clean+1250*WIDTH,(HEIGHT-1250)*PITCH));
    memset(&t,0,sizeof(t));
    coral_migration_request(&t,33,coral_migration_actor("watchdogd"),88);
    coral_migration_request(&t,49,coral_migration_actor("private name"),991);
    coral_migration_commit(&t,CORAL_DM,33,121,20,0);
    coral_migration_commit(&t,CORAL_PL,49,99999,255,0);
    s.dm_kill=t.first[CORAL_DM];
    s.pl_kill=t.first[CORAL_PL];
    coral_bar_format(&text,&s);
    assert(!strcmp(text.row[5],"DM121 S9 N20 UNK0"));
    assert(!strcmp(text.row[6],"PL99999 S9 N255 P991"));
    memset(&t,0,sizeof(t));
    coral_migration_commit(&t,CORAL_DM,10,99999,1,3);
    coral_migration_commit(&t,CORAL_DM,11,150,1,9);
    coral_migration_commit(&t,CORAL_PL,12,177,1,9);
    s.dm_kill=t.first[CORAL_DM];
    s.pl_kill=t.first[CORAL_PL];
    coral_bar_format(&text,&s);
    assert(!strcmp(text.row[5],"DM99999 S9 N1 J3"));
    assert(!strcmp(text.row[6],"PL177 S9 N1 J9"));
    memset(&t,0,sizeof(t));
    coral_migration_commit(&t,CORAL_DM,13,132,1,259);
    coral_migration_label(text.row[5],CORAL_DM,t.first[CORAL_DM]);
    assert(!strcmp(text.row[5],"DM132 S9 N1 J255"));
    s.dm_kill=s.pl_kill=0;
    s.disk|=33ULL<<32;
    coral_bar_format(&text,&s);
    assert(text.alert && !strcmp(text.row[4],"UFS 30336 E33 45.2S"));
    s.swaps=s.beats=s.seconds=UINT32_MAX;
    coral_bar_format(&text,&s);
    assert(!strcmp(text.row[0],"COUNT OVERFLOW"));
    memset(panel,0,sizeof(panel));
    memset(clean,0,sizeof(clean));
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

int main(int argc,char **argv)
{
    uint8_t id[16]={0,1,2,3,4,5,0x56,7,0x88,9,0xaa,0xbb,0xcc,0xdd,0xee,0xff};
    char host[37];
    assert(coral_host_string(id,host));
    assert(!strcmp(host,"00010203-0405-5607-8809-AABBCCDDEEFF"));
    id[8]=0xc0;
    assert(!coral_host_string(id,host) && !host[0]);
    id[8]=0x80;
    id[6]=0x40;
    assert(!coral_host_string(id,host) && !host[0]);
    check_return();
    check_progress();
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
    struct coral_ufs_view error=sample;
    error.seen|=CORAL_HOST_UUID;
    render(panel,&error);
    error.seen|=CORAL_MIGRATION_SEEDED;
    error.health.dm_kill=(134ULL<<32)|(2u<<24)|(1u<<17)|1u;
    render(panel,&error);
    error.health.dm_kill=0;
    error.seen=sample.seen|CORAL_HOST_MISSING;
    render(panel,&error);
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
    error.health=(struct coral_service_health){.thermal=65432,.migrator=65431,
        .tm_exits=1,.dm_exits=55,.dm_status=256|9,.age=UINT32_MAX,.errors=10,
        .reason=CORAL_WHY_MISSING,.missing=CORAL_SENSOR_FIELD|63};
    struct coral_ufs_view empty={0};
    fill(panel,0,0,WIDTH,HEIGHT,DARK);
    render(panel,&sample);
    render(panel,&error);
    error.arm_digest=true;
    error.io=100ULL<<28;
    render(panel,&error);
    assert(arm_labels==1);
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
    // The actual thermalmonitord exit observed at 754 s. Only the
    // app/preferences line may change when the message is added.
    struct coral_ufs_view alert=sample;
    alert.seconds=754;
    alert.beats=71;
    alert.processes=165;
    alert.storage=89143;
    alert.temperature=coral_tsens_sample(754,28,705,628);
    alert.battery=(377ULL<<40)|(4367ULL<<11)|339;
    alert.heat=13;
    alert.mhz[0]=1786u<<16|1037u;
    alert.mhz[1]=2419u<<16|1498u;
    alert.mhz[2]=2842u<<16|1920u;
    alert.batches=(11ULL<<32)|34885;
    alert.io=(40ULL<<44)|(54ULL<<36)|(47ULL<<28)|(15ULL<<20)|2455;
    render(clean,&alert);
    alert.exit_text="TM 61 SIG 9 NS 20";
    warnings=0;
    render(panel,&alert);
    assert(warnings==1);
    assert(!memcmp(panel,clean,949*PITCH));
    assert(memcmp(panel+949*WIDTH,clean+949*WIDTH,56*PITCH));
    assert(!memcmp(panel+1005*WIDTH,clean+1005*WIDTH,(HEIGHT-1005)*PITCH));
    if (argc>=2) {
        if (argc==2) render(panel,&sample);
        else assert(argc==3 && !strcmp(argv[2],"warning"));
        FILE *out=fopen(argv[1],"wb");
        assert(out && fwrite(panel,1,sizeof(panel),out)==sizeof(panel) && !fclose(out));
    }
    puts("PASS live UFS layout, margins, glyphs, error fields and refresh with shorter values");
}
