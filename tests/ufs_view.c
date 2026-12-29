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
static char rows[96][72];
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
    assert(strlen(text)<sizeof(rows[0]));
    strcpy(rows[nboxes],text);
    boxes[nboxes++]=b;
    label(fb,x,y,size,ink,text);
}

#define label checked_label
#include "../drivers/coral_ufs_view.h"
#include "../drivers/coral_bar.h"
#include "../drivers/coral_return_view.h"
#undef label

static bool shown(const char *text)
{
    for (unsigned i=0;i<nboxes;++i)
        if (!strcmp(rows[i],text)) return true;
    return false;
}

static void check_return(void)
{
    struct coral_exit_history exits={0};
    char line[32];
    const char dm[]="BLS CB_DM watchdog: OSDI:private";
    const char si[]="BLS CB_DM_SI watchdog: other";
    const char unrelated[]="other\nBLS CB_DM watchdog: unrelated";
    assert(!coral_exit_record(0,265,32,0,dm,sizeof(dm),0));
    assert(!coral_exit_record(100000,265,32,0,dm,sizeof(dm),1));
    assert(!coral_exit_record(31,512,32,0,dm,sizeof(dm),2));
    coral_save_exit(&exits,coral_exit_record(31,262,32,0,dm,sizeof(dm),0));
    assert(exits.first==exits.last && (exits.first>>42)==1);
    coral_exit_line(line,"SB",exits.first);
    assert(!strcmp(line,"SB31 S6 N32 CB DM"));
    coral_save_exit(&exits,coral_exit_record(2875,265,20,0,dm,sizeof(dm),600));
    coral_exit_line(line,"SB",exits.last);
    assert(!strcmp(line,"SB2875 S9 N20") && (exits.last>>42)==601);
    coral_exit_line(line,"SB",coral_exit_record(2875,262,32,0,unrelated,sizeof(unrelated),100));
    assert(!strcmp(line,"SB2875 S6 N32 BLS"));
    coral_exit_line(line,"SB",coral_exit_record(2875,262,32,0,dm,8,100));
    assert(!strcmp(line,"SB2875 S6 N32 BLS"));
    coral_exit_line(line,"SB",coral_exit_record(2875,265,1,3,NULL,0,10));
    assert(!strcmp(line,"SB2875 S9 N1 J3"));
    coral_exit_line(line,"TM",coral_exit_record(2875,0,0,0,NULL,0,20));
    assert(!strcmp(line,"TM2875 R0 N0"));
    coral_save_exit(&exits,coral_exit_record(99999,255,32,0,si,sizeof(si),CORAL_EXIT_TIME_MAX));
    coral_exit_line(line,"SB",exits.last);
    assert(!strcmp(line,"SB99999 R255 N32 CB DM SI"));
    coral_exit_line(line,"SB",exits.first);
    assert(!strcmp(line,"SB31 S6 N32 CB DM"));
    assert(!(coral_exit_record(31,265,20,0,NULL,0,CORAL_EXIT_TIME_MAX+1)>>42));

    uint64_t count=0;
    coral_count_vote(&count,0,2000);
    coral_count_vote(&count,1000,0);
    coral_count_vote(&count,3000,2000);
    assert(!count);
    coral_count_vote(&count,2000,2000);
    coral_count_vote(&count,650,2000);
    assert(count==(1ULL<<32)+2);
    count=UINT64_MAX;
    coral_count_vote(&count,500,2000);
    assert(count==UINT64_MAX);

    struct coral_worker base={0},w={.uid=15,.cpu_ms=340,.pid=123,.seconds=61};
    assert(!coral_worker_span(&base,w));
    w.seconds+=160;
    w.cpu_ms+=3409;
    uint64_t span=coral_worker_span(&base,w);
    char duration[40];
    coral_worker_line(duration,span);
    assert(!strcmp(duration,"PL123 160S CPU3.4S"));
    ++w.uid;
    assert(!coral_worker_span(&base,w)); // same PID on a different task
    ++w.seconds;
    assert(coral_worker_span(&base,w)>>43==1);
    w.cpu_ms=10;
    assert(!coral_worker_span(&base,w)); // counter reset
    assert(!coral_worker_span(&base,(struct coral_worker){0}));
    assert(!coral_worker_span(&base,w)); // no interpolation over missing samples

    struct coral_end_view v={.reason="XNU RETURN"};
    coral_end_detail(&v,NULL,NULL,0,0,0);
    nboxes=0;
    coral_draw_end_view(panel,&v);
    assert(shown("XNU RETURN") && shown("SB NO EXIT SEEN") && shown("BL OFF"));
    assert(shown("DM X0 PL TRACE OFF") && shown("SITE --") && shown("RET --"));

    // Deliberately extreme field widths, multiple simultaneous reasons,
    // the full sensor bit set and a long valid task and source name.
    v=(struct coral_end_view){
        .reason="PANIC WD THERMAL",.sb_first=exits.first,.sb_last=exits.last,.trace=true,
        .missing=UINT64_MAX,.display={UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX},.plugins=8191,.wrappers=UINT32_MAX,
        .failures=UINT32_MAX,.swaps=UINT32_MAX,.products0=UINT64_MAX,
        .tm_first=exits.first,.tm_last=exits.last,.dm_last=exits.last,.pl_failed=exits.last,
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
    assert(shown("RET 16777215 P 1K/512K") && shown("BL I255 X255 R255 D255"));
    assert(shown("UI255/255 A255 S255 PO255/255 R255 E255/255"));
    assert(shown("MASK FFFFFFFFFFFFFFFF") && shown("LONG_SOURCE_FILE_NAME.CPP 12345"));
    assert(shown("LONG_PROCESS_123 PID 123456") && shown("CRASH RUNNINGBOARDD"));
    assert(shown("SB99999 R255 N32 CB DM SI") && shown("PL99999 R255 N32 CB DM SI"));
    memset(panel,0,sizeof(panel));
}

// Synthetic illustration. Values in this fixture are never device evidence.
static void render_end(void)
{
    static const char log[]="panic(cpu 1): userspace panic: watchdogd reported an expired service SpringBoard @coral_watchdog.h:189\n"
        "Panicked task 0x1234: 9 threads: pid 56: watchdogd\n";
    struct coral_return_info info={.caller=100+4*(2742025+1),.text=sizeof(log),.used=289*1024,.panic=true};
    struct coral_end_view v={
        .reason=coral_final_label(false,log,sizeof(log),true,NULL),.trace=true,
        .services=65535,.swaps=3832,.wrappers=5,.failures=1,.display={3},
        .memory=(1247ULL<<32)|224,.range=(401ULL<<32)|245,.longest=(1930ULL<<43)|(417ULL<<17)|411,
        .cache={.lookups=850111,.unique=78000,.repeats=10346,.p99={8,2048}},
        .tm_delivery=(1108ULL<<32)|(25<<8)|18,
        .sb_first=coral_exit_record(31,265,20,0,NULL,0,5150),
        .sb_last=coral_exit_record(2837,265,20,0,NULL,0,5320),
        .tm_first=coral_exit_record(61,265,20,0,NULL,0,530),
        .tm_last=coral_exit_record(1108,265,20,0,NULL,0,2690),
        .pl_failed=coral_exit_record(2520,257,2,0,NULL,0,5108),
        .vote={(1800ULL<<32)|5400,(1350ULL<<32)|5400,(2700ULL<<32)|5400},
        .products0=0xffffffffffffULL,
        .u={.seen=15|CORAL_SETUP_PREFS|CORAL_APPS|CORAL_HOST_UUID|CORAL_DISPLAY_CONFIGURED,
            .setup=9,.jobs=8,.processes=174,.springboard=2887,.backboard=65,.seconds=5454,.beats=542,
            .vnodes=18152,.vnode_target=32768,.clock_mode=2,.mhz={1306,1920,2419},
            .battery=(2724ULL<<40)|(4374ULL<<11)|318,.temperature=coral_tsens_sample(5450,28,713,640),
            .peak_channel=8,.heat=125,.storage=88412,.sweep=31ULL<<48,.batches=10ULL<<32,
            .products=0x03ff03ff03ffULL,.io=(35ULL<<28)|(26ULL<<20)|916,
            .health={.thermal=1375,.migrator=123,.tm_exits=4,.recent=26,.direct=20,.age=3,
                     .reason=CORAL_WHY_CHECKIN}}
    };
    coral_end_detail(&v,log,&info,100,UINTPTR_MAX,0);
    nboxes=0;
    coral_draw_end_view(panel,&v);
    assert(shown("PANIC WD SPRINGBOARD") && shown("WATCHDOGD PID 56"));
    assert(shown("CORAL_WATCHDOG.H 189") && shown("SB31 S9 N20") && shown("5150S"));
    assert(shown("TM61 S9 N20") && shown("TM MISSED CHECKIN") && shown("TM1108 S9 N20"));
    assert(shown("PL2520 S1 N2") && shown("BL I3 X0 R0 D0") && shown("LOCK 91.6S"));
    assert(shown("BELOW MAX 33% 25% 50%"));
    assert(shown("RAMFS 224M") && shown("AVAIL 1247M") && shown("PL411 1930S CPU41.7S"));
    assert(shown("RAM HI 245M") && shown("AV LO 401M") && shown("EXIT HID 25 T18"));
    assert(shown("U78000 R10346 H8 M2048"));
    assert(shown("PPS0/0") && shown("UFS / 64K"));
    v.u.link=0x266d2489ULL<<32 | 0x266d2492u;
    v.u.skin=3458;
    v.u.fcc=40;
    nboxes=0;
    coral_draw_end_view(clean,&v);
    assert(shown("UFS L1-2 G3B") && !shown("UFS / 64K"));
    assert(shown("1306/1920/2419 SK34.58") && shown("FCC2000 LO 33% 25% 50%"));
    v.u.skin=5ULL<<60;
    nboxes=0;
    coral_draw_end_view(clean,&v);
    assert(shown("1306/1920/2419 SK E5") && shown("FCC -- LO 33% 25% 50%"));
    v.u.fcc=3u<<24;
    nboxes=0;
    coral_draw_end_view(clean,&v);
    assert(shown("FCC E3 LO 33% 25% 50%"));
    memset(clean,0,sizeof(clean));
}

static void check_services(void)
{
    assert(coral_server_role("lsd")==CORAL_LS && coral_server_role("lsdx")==CORAL_SERVERS);
    assert(coral_server_role("installd")==CORAL_MI && coral_server_role("com.apple.mobile.installd")==CORAL_MI);
    assert(coral_server_role("containermanagerd")==CORAL_CM);
    assert(coral_server_role(NULL)==CORAL_SERVERS);
    struct coral_server_frame a={.at=1000},b={.at=3000};
    coral_server_add(&a,CORAL_LS,(struct coral_server_time){12,1000,300,210,0,81});
    coral_server_add(&a,CORAL_LS,(struct coral_server_time){11,1000,800,800,0,65});
    coral_server_add(&a,CORAL_MI,(struct coral_server_time){13,1000,900,400,0,90});
    assert(a.task[CORAL_LS].pid==65 && a.task[CORAL_LS_OTHER].pid==81);
    // Second lsd becomes first. Installer has the same PID but a different incarnation.
    coral_server_add(&b,CORAL_LS,(struct coral_server_time){12,3000,2800,2210,0,81});
    coral_server_add(&b,CORAL_MI,(struct coral_server_time){14,3000,1000,500,0,90});
    for (unsigned i=0;i<8;i++) b.idle[i]=i<4 ? 500 : 2000;
    struct coral_server_report r=coral_server_rates(&a,&b);
    assert(r.task[CORAL_LS].valid && r.task[CORAL_LS].cpu==125 && r.task[CORAL_LS].perf==100);
    assert(!r.task[CORAL_MI].valid && !r.task[CORAL_CM].pid);
    assert(r.idle_valid && r.busy[0]==300 && !r.busy[1]);
    assert(!coral_server_rates(&b,&b).task[CORAL_LS].valid);
    struct coral_server_frame gap={0};
    assert(!coral_server_rates(&gap,&b).task[CORAL_LS].valid);
    b.task[0].perf=10; b.idle[0]=3000;
    r=coral_server_rates(&a,&b);
    assert(!r.task[0].valid && !r.idle_valid);
    b.task[0].perf=210; b.task[0].all=300;
    r=coral_server_rates(&a,&b);
    assert(r.task[0].valid && !r.task[0].cpu);
    coral_server_add(&b,CORAL_LS,(struct coral_server_time){14,3000,400,400,0,102});
    coral_server_add(&b,CORAL_LS,(struct coral_server_time){10,3000,400,400,0,83});
    assert(b.extra && b.task[0].pid==83 && b.task[1].pid==81);
    const struct coral_manifest_directory dirs[]={{3,0},{10,1},{UINT64_MAX,0}};
    assert(coral_manifest_index(dirs,3,1)==3 && coral_manifest_index(dirs,3,3)==0);
    assert(coral_manifest_index(dirs,3,10)==1 && coral_manifest_index(dirs,3,11)==3);
    assert(coral_manifest_index(dirs,3,UINT64_MAX)==2 && coral_manifest_index(dirs,0,0)==0);
    uint32_t words[2]={0};
    for (unsigned i=0;i<64;i++) assert(coral_manifest_first(words,i));
    for (unsigned i=64;i;i--) assert(!coral_manifest_first(words,i-1));
}

// Scale a frame to the panel with the pinned framebuffer driver's own
// arithmetic (sample_at, blend and panelSpan for a full-screen layer).
static uint32_t mix(uint32_t a,uint32_t b,uint32_t w)
{
    uint32_t rb=((a&0xff00ff)*(256-w)+(b&0xff00ff)*w)>>8&0xff00ff;
    uint32_t ga=((a>>8&0xff00ff)*(256-w)+(b>>8&0xff00ff)*w)&0xff00ff00;
    return rb|ga;
}
static int64_t place(int64_t i,int64_t in,int64_t out)
{
    int64_t at=((2*i+1)*in-out)*128/out;
    return at<0 ? 0 : at>(in-1)*256 ? (in-1)*256 : at;
}
static void compose(uint32_t *out,const uint32_t *in,int w,int h)
{
    for (int y=0;y<(int)HEIGHT;y++) {
        int64_t v=place(y,h,HEIGHT);
        const uint32_t *a=in+(v>>8)*w,*b=(v&255) && (v>>8)+1<h ? a+w : a;
        for (int x=0;x<(int)WIDTH;x++) {
            int64_t u=place(x,w,WIDTH);
            int c=(int)(u>>8),n=(u&255) && c+1<w;
            uint32_t l=mix(a[c],b[c],v&255),r=n ? mix(a[c+1],b[c+1],v&255) : l;
            out[y*(int)WIDTH+x]=n ? mix(l,r,u&255) : l;
        }
    }
}
static void box(uint32_t *fb,unsigned w,unsigned x,unsigned y,unsigned bw,unsigned bh,uint32_t ink)
{
    for (unsigned r=y;r<y+bh;r++) for (unsigned c=x;c<x+bw;c++) fb[r*w+c]=ink;
}

// The bar's place on an iPhone 11 screen is not known before a phone run.
// Every plausible one has to be found, with no text on the bar itself.
static void check_scaled(void)
{
    enum { W=828, H=1792 };
    static uint32_t frame[W*H];
    struct coral_bar_text full={.extended=true};
    for (unsigned i=0;i<CORAL_BAR_ROWS;i++) memcpy(full.row[i],"ROW",4);
    for (unsigned i=0;i<CORAL_BAR_DETAILS;i++) memcpy(full.services[i],"ROW",4);
    static const struct { unsigned y,w,h; bool logo; } bars[]={
        {760,600,8,false},{800,460,8,false},{880,600,8,false},{926,590,8,false},{932,600,6,false},
        {960,500,12,false},{1100,600,8,false},{1300,440,10,false},{1600,600,8,false},
        {1100,600,8,true},{1200,440,8,true}};
    for (unsigned k=0;k<sizeof(bars)/sizeof(*bars);k++) {
        for (unsigned done=0;done<=bars[k].w;done+=bars[k].w/4) {
            for (unsigned i=0;i<W*H;i++) frame[i]=0xff000000u;
            if (bars[k].logo) box(frame,W,414-80,896-100,160,190,0xffffffffu);
            unsigned x=(W-bars[k].w)/2;
            box(frame,W,x,bars[k].y,bars[k].w,bars[k].h,0xff4d4d4du);
            box(frame,W,x,bars[k].y,done,bars[k].h,0xffffffffu);
            compose(panel,frame,W,H);
            struct coral_bar_place at={0};
            assert(coral_bar_find(panel,&at) && at.logo==bars[k].logo);
            nboxes=0;
            assert(coral_bar_draw(panel,&full) && nboxes==CORAL_BAR_ROWS+CORAL_BAR_DETAILS);
            for (unsigned i=0;i<nboxes;i++)
                assert(boxes[i].bottom<=at.top || boxes[i].y>=at.bottom);
        }
    }
    // Scenes that must end the trace: black, a home indicator, a colored
    // or off-center bar, text above the bar and a full white frame.
    for (unsigned scene=0;scene<7;scene++) {
        for (unsigned i=0;i<W*H;i++) frame[i]=scene==6 ? 0xffffffffu : 0xff000000u;
        if (scene==1) box(frame,W,279,1766,270,10,0xffffffffu);
        if (scene==2) box(frame,W,114,926,600,8,0xff2060ffu);
        if (scene==3) box(frame,W,20,926,600,8,0xffffffffu);
        if (scene==4) {
            box(frame,W,114,926,600,8,0xffffffffu);
            box(frame,W,60,300,700,60,0xffffffffu);
        }
        if (scene==5) box(frame,W,114,926,600,60,0xffffffffu);
        compose(panel,frame,W,H);
        nboxes=0;
        assert(!coral_bar_draw(panel,&full) && !nboxes);
    }
    memset(panel,0,sizeof(panel));
}

static void check_hooks(struct coral_bar_sample s)
{
    struct coral_bar_text text={0};
    assert(!strcmp(coral_display_source(CORAL_UI_SETUP),"SpringBoard"));
    assert(!strcmp(coral_display_source(CORAL_PB_REPLACED),"PosterBoard"));
    assert(!strcmp(coral_display_source(CORAL_EDR_STARTED),"backboardd"));
    assert(coral_display_record(s.display,CORAL_UI_INSTALLED));
    assert(coral_display_record(s.display,CORAL_UI_ACTIVATED));
    for (unsigned i=0;i<3;i++) assert(coral_display_record(s.display,CORAL_UI_SETUP));
    assert(coral_display_record(s.display,CORAL_PB_INSTALLED));
    assert(coral_display_record(s.display,CORAL_PB_REPLACED));
    assert(coral_display_record(s.display,CORAL_EDR_STARTED));
    unsigned copy[CORAL_DISPLAY_WORDS];
    coral_display_copy(copy,s.display);
    assert(!memcmp(copy,s.display,sizeof(copy)) && copy[0]==0x01ff0001u);
    static const char *const rows[]={"BL I1 X0 R255 D1","UI1/0 A1 S3","PO1/0 R1 E1/0"};
    for (unsigned i=0;i<6;i++) {
        s.seconds=180+10*i;
        coral_bar_format(&text,&s);
        assert(!strcmp(text.row[5],rows[i%3]));
    }
    memset(s.display,255,sizeof(s.display));
    for (unsigned i=0;i<3;i++) {
        s.seconds=180+10*i;
        coral_bar_format(&text,&s);
        assert(strlen(text.row[5])<=25 && strcmp(text.row[5],"COUNT OVERFLOW"));
    }
}

static void check_progress(void)
{
    check_services();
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
    struct coral_bar_place at;
    fill(clean,278,1569,884,12,0xff4d4d4du);
    for (unsigned i=0;i<=884;i++) {
        clean[1575*WIDTH+278+(i ? i-1:0)]=i ? 0xffffffff : 0xff4d4d4du;
        assert(coral_bar_find(clean,&at));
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
    const unsigned absent[]={11,CORAL_DISPLAY_EVENTS,15,16,UINT32_MAX};
    for (unsigned i=0;i<sizeof(absent)/sizeof(*absent);i++)
        assert(!coral_display_record(s.display,absent[i]) && !coral_display_source(absent[i]));
    assert(coral_display_record(s.display,CORAL_BL_INSTALLED));
    for (unsigned i=0;i<260;++i) assert(coral_display_record(s.display,CORAL_BL_REQUEST));
    assert(coral_display_record(s.display,CORAL_BL_DONE));
    coral_bar_format(&text,&s);
    assert(!strcmp(text.row[5],"BL I1 X0 R255 D1"));
    check_hooks(s);
    // Each presentation starts from a fresh compositor surface, never
    // the previous frame with the trace overlaid.
    memcpy(panel,clean,sizeof(panel));
    nboxes=0;
    assert(coral_bar_draw(panel,&text) && nboxes==6);
    assert(!memcmp(panel+1190*WIDTH,clean+1190*WIDTH,(HEIGHT-1190)*PITCH));
    s.worker=(71ULL<<43)|(4ULL<<17)|401;
    coral_bar_format(&text,&s);
    assert(text.worker && !strcmp(text.row[6],"PL401 71S CPU0.4S"));
    memcpy(panel,clean,sizeof(panel));
    nboxes=0;
    assert(coral_bar_draw(panel,&text) && nboxes==7);
    assert(!memcmp(panel+1246*WIDTH,clean+1246*WIDTH,(HEIGHT-1246)*PITCH));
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
    assert(!text.worker);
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
    s.cache=(struct coral_cache_sample){
        .lookups=277781,.direct=25328,.unique=22000,.repeats=8270,.used=198,.hinted=200,
        .bytes=1078ULL<<20,.clear_ticks=73*1920000,.p95={8,512},.p99={16,2048},
        .fills={25100,24700,24600,24200,23900,23500,23100,22200}
    };
    s.memory=(1478ULL<<32)|221;
    s.seen=CORAL_POWERLOG_WRITTEN|CORAL_POWERLOG_ATTEMPT;
    s.disk=30336;
    s.display_enabled=true;
    s.worker=(90ULL<<43)|(235ULL<<17)|621;
    coral_bar_format(&text,&s);
    assert(!text.alert && text.extended && text.worker);
    assert(strstr(text.row[3]," PPS1/1"));
    assert(!strcmp(text.row[7],"N277781 D25328 U22000"));
    assert(!strcmp(text.row[8],"8W4 25100 24700 24600"));
    assert(!strcmp(text.row[9],"8W64 24200 23900 23500"));
    assert(!strcmp(text.row[10],"512 23100 1G 22200"));
    assert(!strcmp(text.row[11],"R8270 W198/200 C7.3S"));
    assert(!strcmp(text.row[12],"H8/16 M512/2048 US"));
    assert(!strcmp(text.row[13],"RAM221 A1478 RD1078M"));
    memcpy(panel,clean,sizeof(panel));
    nboxes=0;
    assert(coral_bar_draw(panel,&text) && nboxes==CORAL_BAR_ROWS);
    assert(!memcmp(panel+1500*WIDTH,clean+1500*WIDTH,(HEIGHT-1500)*PITCH));
    s.cache.p95[0]=s.cache.p99[0]=0;
    s.cache.p95[1]=16384;
    s.cache.p99[1]=UINT32_MAX;
    coral_bar_format(&text,&s);
    assert(!strcmp(text.row[12],"H--/-- M17K/LONG US"));
    s.cache.capacity=1024;
    coral_bar_format(&text,&s);
    assert(text.sensor_error && !strcmp(text.row[7],"SK -- FCC -- C1024M"));
    s.skin=4062;
    s.fcc=36;
    s.wait_sb=2; s.wait_tm=6; s.wait_dm=10; s.wait_pl=99;
    s.mount_ms=85; s.writer_ms=4852;
    s.bundle="01 00LAUNCHSERVIC";
    s.seconds=99;
    s.die=coral_tsens_sample(102,28,725,650);
    s.cell=(48ULL<<40)|(4362ULL<<11)|278;
    s.peak_channel=8;
    coral_bar_format(&text,&s);
    assert(!strcmp(text.row[7],"SK40.62 FCC1800 C1024M"));
    assert(!strcmp(text.row[8],"BND 01 00LAUNCHSERVIC"));
    assert(!strcmp(text.row[9],"WAIT S2 T6 D10 P99"));
    assert(!strcmp(text.row[10],"L85/4852 V28 B27.8"));
    assert(!strcmp(text.row[11],"DIE65.0 M72.5 A8 F0"));
    assert(!strcmp(text.row[12],"H--/-- M17K/LONG US"));
    assert(!text.alert && !text.sensor_error);
    s.seconds=100;
    coral_bar_format(&text,&s);
    assert(!strcmp(text.row[12],"D25328 G22200 R8270"));
    s.lmh=(struct coral_lmh_report){.status=CORAL_LMH_READY,.events={3,5},
        .thermal=(2<<16)|(64<<8)|64,.rate=(2419u<<16)|1786};
    s.seconds=120;
    coral_bar_format(&text,&s);
    assert(!strcmp(text.row[12],"LMH 1786/2419 ISO40"));
    s.seconds=130;
    coral_bar_format(&text,&s);
    assert(!strcmp(text.row[12],"IRQ 3/5 HI2 SV40"));
    s.seconds=140;
    s.die_recovered=612;
    s.die_missing=2;
    s.limit_low_mhz[1]=1402;
    coral_bar_format(&text,&s);
    assert(!strcmp(text.row[12],"T612/2 L0/1402"));
    s.die_recovered=s.die_missing=UINT32_MAX;
    s.limit_low_mhz[0]=1766;
    coral_bar_format(&text,&s);
    assert(!strcmp(text.row[12],"T999999/999999 L1766/1402"));
    s.lmh.status=CORAL_LMH_IRQ1;
    s.lmh.error=-12;
    coral_bar_format(&text,&s);
    assert(text.sensor_error && !strcmp(text.row[12],"LMH E18 RC-12"));
    s.lmh=(struct coral_lmh_report){0};
    s.seconds=100;
    coral_bar_format(&text,&s);
    memcpy(panel,clean,sizeof(panel));
    nboxes=0;
    assert(coral_bar_draw(panel,&text) && nboxes==CORAL_BAR_ROWS);
    assert(!memcmp(panel+1500*WIDTH,clean+1500*WIDTH,(HEIGHT-1500)*PITCH));
    s.servers=(struct coral_server_report){
        .enabled=true,.idle_valid=true,.busy={317,65},.apps=264,.extensions=601,.opens=1521,
        .task={{81,125,100,0,true},{0},{90,0,0,0,false},{96,0,0,0,true}},.ls_exits=1};
    coral_bar_format(&text,&s);
    nboxes=0;
    memcpy(panel,clean,sizeof(panel));
    assert(coral_bar_draw(panel,&text) && nboxes==CORAL_BAR_ROWS+6);
    assert(shown("LS81 CPU125 P100") && shown("MI90 SAMPLE --") && shown("CM96 CPU0 P0"));
    assert(shown("OPEN A264 E601 N1521") && shown("BUSY P317 E65") && shown("EXIT LS1 MI0"));
    assert(!memcmp(panel+1500*WIDTH,clean+1500*WIDTH,140*PITCH));
    assert(!memcmp(panel+2096*WIDTH,clean+2096*WIDTH,(HEIGHT-2096)*PITCH));
    s.servers=(struct coral_server_report){0};
    coral_bar_format(&text,&s);
    assert(!text.services[0][0] && !text.services[5][0]);
    s.cache.capacity=4;
    s.skin=9ULL<<60;
    s.fcc=2u<<24;
    s.cell=13ULL<<56;
    s.die=coral_tsens_sample(105,0,725,-2730);
    s.input_cuts=2;
    coral_bar_format(&text,&s);
    assert(text.sensor_error && !strcmp(text.row[7],"SK ERR9 FCC ERR2"));
    assert(!strcmp(text.row[10],"L85/4852 V0 BAT E13"));
    assert(!strcmp(text.row[11],"DIE UNAVAILABLE F2"));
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
    render_end();
    check_return();
    check_scaled();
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
    error.mac=31;
    render(panel,&error);
    assert(shown("UFS MAC OK"));
    error.mac=27;
    render(panel,&error);
    assert(shown("UFS MAC XB") && !shown("UFS MAC OK"));
    error.mac=0;
    error.lmh=(struct coral_lmh_report){.status=CORAL_LMH_READY,.events={1,2},.thermal=64};
    error.seconds=4;
    render(panel,&error);
    assert(shown("XNU UFS LOG") && shown("T28/28 LMH OK") && shown("IRQ 1/2 I40"));
    error.lmh=(struct coral_lmh_report){.status=CORAL_LMH_COMMAND,.error=-4};
    render(panel,&error);
    assert(shown("LMH E6") && shown("RC -4"));
    error=sample;
    assert(!shown("L2 G3B"));
    error.link=0x266d2489ULL<<32 | 0x266d2492u;
    render(panel,&error);
    assert(shown("L1-2 G3B") && !shown("TEST"));
    error.link=0x266d2489u;
    render(panel,&error);
    assert(shown("L1 G3B") && !shown("L1-2 G3B"));
    error.link=UINT64_MAX;
    render(panel,&error);
    assert(shown("L7 G7-"));
    error.link=3ULL<<32;
    render(panel,&error);
    assert(shown("LINK N3") && !shown("TEST"));
    error=sample;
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
        else if (argc==3 && !strcmp(argv[2],"end")) render_end();
        else assert(argc==3 && !strcmp(argv[2],"warning"));
        FILE *out=fopen(argv[1],"wb");
        assert(out && fwrite(panel,1,sizeof(panel),out)==sizeof(panel) && !fclose(out));
    }
    puts("PASS live UFS and terminal layouts, margins, glyphs, error fields and refresh with shorter values");
}
