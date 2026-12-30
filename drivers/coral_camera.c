// SPDX-License-Identifier: APSL-2.0
// coral_camera.h and coral_capture.h on the phone. Only in builds with
// CORAL_CAMERA=1, and there only when phone-usb asks: one camera gets its supplies
// and says its name or takes a picture, and is turned off again.
#include "coral_ufs_profile.h"
#if CORAL_CAMERA
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <sys/systm.h>
#include <sys/board/input.h>
#include "kernel.h"
#include "board.h"
#define HAKIOS_MMIO_EXACT
#include "mmio.h"
#include "time.h"
#include "spmi.h"
#include "cache.h"
#include "smmu.h"
#include "cmd_db.h"
#include "rpmh.h"
#include <kern/kalloc.h>
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>
#include <mach/vm_param.h>
#include <vm/memory_types.h>
#include "coral_camera.h"
#include "coral_capture.h"
#include "coral_live.h"
#include "coral_lens.h"
#include "coral_torch.h"
#include <sys/board/camera.h>
#include <sys/conf.h>
#include <sys/errno.h>
#include <sys/proc.h>
#include <sys/uio.h>
#include <miscfs/devfs/devfs.h>
#include "coral_camera_tables.h"        // tools/camera_sensors.py

// Every register this file can reach.
static struct { uint32_t at,bytes; vm_offset_t to; } cam_maps[]={
    {0x03900000,0x100000,0},            // The pins' north tile
    {0x0010b000,0x1000,0},              // The camera's two gates in the global clock controller
    {CAM_CC,0x10000,0},
    {CAP_PHY,0x3000,0},{CAP_CSID,0x1000,0},{CAP_IFE,0x4000,0},
};
static vm_offset_t cam_address(uint32_t at)
{
    for (unsigned i=0;i<sizeof(cam_maps)/sizeof(cam_maps[0]);i++)
        if (at-cam_maps[i].at<cam_maps[i].bytes) return cam_maps[i].to+(at-cam_maps[i].at);
    panic("camera: no such register %x",at);
}
static uint32_t cam_get(uint32_t at)
{
    uint32_t v=rd(cam_address(at));
    __asm__ volatile("dsb sy" ::: "memory");
    return v;
}
static void cam_put(uint32_t at,uint32_t v)
{
    __asm__ volatile("dsb sy" ::: "memory");
    wr(cam_address(at),v);
    __asm__ volatile("dsb sy" ::: "memory");
}
static void cam_nap(unsigned us)
{
    if (us<1000) delay((int)us);
    else delay_for_interval(us,NSEC_PER_USEC);
}

static struct hakios_spmi cam_arb;
static struct { int channel; vm_offset_t write; } cam_gpio[13];
static bool cam_gpio_find(unsigned n)
{
    bool ours=false;
    if (n!=6 && n!=7 && n!=9) return false;                 // The cameras' resets, nothing else of PM8150L
    if (cam_gpio[n].write) return true;
    int channel=hakios_spmi_find(&cam_arb,(uint16_t)(0x4c0+n-1),&ours);
    if (channel<0 || !ours) return false;
    cam_gpio[n].channel=channel;
    cam_gpio[n].write=ml_io_map(0x0c600000UL+ARB_WRITE_CHANNEL*(unsigned)channel,ARB_WRITE_SIZE);
    return cam_gpio[n].write!=0;
}
static bool cam_gpio_get(unsigned n,uint8_t reg,uint8_t *v)
{
    if (!cam_gpio_find(n)) return false;
    hakios_spmi_lock();
    const char *problem=hakios_spmi_read(hakios_spmi_observer(&cam_arb,(uint32_t)cam_gpio[n].channel),reg,v,1);
    hakios_spmi_unlock();
    return !problem;
}
static bool cam_gpio_set(unsigned n,uint8_t reg,uint8_t v)
{
    if (!cam_gpio_find(n)) return false;
    hakios_spmi_lock();
    const char *problem=hakios_spmi_write(cam_gpio[n].write,reg,v);
    hakios_spmi_unlock();
    return !problem;
}

static const struct coral_cam_io cam_io={{cam_get,cam_put,cam_nap},cam_gpio_get,cam_gpio_set};

// ---- supplies the cameras share ----------------------------------------------
// The memory rail at SVS_L1, for the PLLs, and 1.2 V for the receivers. Asked for
// and never given back: the display lives on the same 1.2 V, and a vote of ours
// replaces the one that turned it on.
static bool cam_votes(void)
{
    static bool done;
    const struct hakios_board *b=hakios_board();
    if (done) return true;
    vm_offset_t rsc=ml_io_map(b->rpmh.rsc,0x10000),db=ml_io_map_unmappable(b->rpmh.cmd_db,b->rpmh.cmd_db_size,VM_WIMG_WCOMB);
    if (!rsc || !db || !hakios_cmd_db_valid((const struct cmd_db_header *)db)) return false;
    uint16_t levels[16];
    unsigned count=0,at=0;
    uint32_t mx=hakios_cmd_db_levels((const struct cmd_db_header *)db,b->rpmh.cmd_db_size,"mx.lvl",levels,16,&count);
    uint32_t phy=hakios_cmd_db_address((const struct cmd_db_header *)db,b->rpmh.cmd_db_size,"ldoc3");
    ml_io_unmap(db,b->rpmh.cmd_db_size);
    while (at<count && levels[at]<192) at++;
    if (!mx || at==count || !phy || phy&3) { printf("CORAL CAMERA its supplies are not in the command database\n"); return false; }
    const uint32_t to[3]={mx,phy,phy+4},value[3]={at,1200,1};
    const char *problem=hakios_rpmh_send_shared(rsc,b->rpmh.tcs_offset,to,value,3,false);
    printf("CORAL CAMERA memory rail at step %u and 1200 mV: %s\n",at,problem ? problem : "on");
    return done=!problem;
}

// ---- memory the cameras may write to -------------------------------------------
extern lck_mtx_t hakios_smmu_lock;
enum { FRAME_AT=0x40000000, FRAME_ROOM=63<<20 };            // As the writer sees it. Room for three frames of the largest sensor
static vm_offset_t frame_at,frame_tables,frame_smmu,frame_second,frame_context;
static uint32_t frame_match=~0u,frame_number;
static bool cam_memory(void)
{
    enum { THIRDS=FRAME_ROOM>>21, TABLES=(2+THIRDS)*4096 };
    if (frame_context) return true;
    if (!frame_at && kmem_alloc(kernel_map,&frame_at,FRAME_ROOM,KMA_KOBJECT|KMA_ZERO|KMA_DATA,VM_KERN_MEMORY_IOKIT)!=KERN_SUCCESS) return false;
    if (!frame_tables && kmem_alloc(kernel_map,&frame_tables,round_page(TABLES),KMA_KOBJECT|KMA_ZERO|KMA_DATA,VM_KERN_MEMORY_IOKIT)!=KERN_SUCCESS) return false;
    if (!frame_smmu && !(frame_smmu=ml_io_map(0x15000000,0x1000))) return false;
    uint64_t *root=(uint64_t *)frame_tables,*second=(uint64_t *)(frame_tables+4096);
    root[FRAME_AT>>30]=kvtophys((vm_offset_t)second)|3;
    for (unsigned n=0;n<THIRDS;n++) {
        uint64_t *third=(uint64_t *)(frame_tables+(2+n)*4096);
        second[n]=kvtophys((vm_offset_t)third)|3;
        for (unsigned p=0;p<512;p++) third[p]=kvtophys(frame_at+((vm_offset_t)n<<21)+4096ul*p)|3|1ull<<6|2ull<<8|1ull<<10|1ull<<11;
    }
    hakios_cache_flush(frame_tables,frame_tables+TABLES);
    // An unused entry and an unused context, and nobody else on the writers' streams.
    bool used[256]={0},ok=true;
    lck_mtx_lock(&hakios_smmu_lock);
    uint32_t id0=rd(frame_smmu+SMMU_IDR0),id1=rd(frame_smmu+SMMU_IDR1),size=id1>>31 ? 0x10000 : 0x1000,pages=2u<<(id1>>28&7);
    if (2*pages*size!=0x100000 || rd(frame_smmu+SMMU_SCR0)&1) ok=false;
    frame_match=~0u;
    for (uint32_t n=0;ok && n<(id0&0xff) && SMMU_SMR(n)<0xc00;n++) {
        uint32_t smr=rd(frame_smmu+SMMU_SMR(n)),s2cr=rd(frame_smmu+SMMU_S2CR(n));
        if (!(smr>>31)) { if (frame_match==~0u) frame_match=n; continue; }
        used[s2cr&0xff]=true;
        if (!(((smr&0x7fff)^CAP_STREAM)&~((smr>>16&0x7fff)|CAP_STREAMS))) ok=false;
    }
    for (frame_number=0;frame_number<(id1&0xff) && used[frame_number];frame_number++) { }
    ok=ok && frame_match!=~0u && frame_number<(id1&0xff);
    vm_offset_t context=0;
    if (ok) {
        frame_second=ml_io_map(0x15000000ul+size,0x1000);
        context=ml_io_map(0x15000000ul+(uint64_t)(pages+frame_number)*size,0x1000);
        ok=frame_second && context && !(rd(context+SMMU_CB_SCTLR)&1);
    }
    if (ok) {
        uint64_t at=kvtophys(frame_tables)|(uint64_t)frame_number<<48;
        wr(context+SMMU_CB_SCTLR,0);
        wr(frame_second+SMMU_CBA2R(frame_number),SMMU_CBA2R_64_BIT);
        wr(frame_second+SMMU_CBAR(frame_number),SMMU_CBAR_STAGE_1);
        wr(context+SMMU_CB_TCR2,SMMU_TCR2);
        wr(context+SMMU_CB_TCR,SMMU_TCR_39_BITS);
        wr(context+SMMU_CB_TTBR0,(uint32_t)at);
        wr(context+SMMU_CB_TTBR0+4,(uint32_t)(at>>32));
        wr(context+SMMU_CB_TTBR1,0);
        wr(context+SMMU_CB_TTBR1+4,0);
        wr(context+SMMU_CB_MAIR0,SMMU_MAIR0);
        wr(context+SMMU_CB_MAIR1,0);
        wr(context+SMMU_CB_FSR,SMMU_FSR_ALL);
        wr(context+SMMU_CB_TLBIASID,frame_number);
        wr(context+SMMU_CB_TLBSYNC,1);
        for (unsigned i=0;i<1000 && rd(context+SMMU_CB_TLBSTATUS)&1;i++) delay(10);
        ok=rd(context+SMMU_CB_TTBR0)==(uint32_t)at && rd(context+SMMU_CB_TCR)==SMMU_TCR_39_BITS && !(rd(context+SMMU_CB_TLBSTATUS)&1);
    }
    if (ok) {
        // On, faults told, no fault ends in the whole phone. Then the streams.
        wr(context+SMMU_CB_SCTLR,1u<<0|1u<<1|1u<<2|1u<<5|1u<<8|1u<<12);
        wr(frame_smmu+SMMU_S2CR(frame_match),frame_number);
        wr(frame_smmu+SMMU_SMR(frame_match),1u<<31|(uint32_t)CAP_STREAMS<<16|(CAP_STREAM&~CAP_STREAMS));
        frame_context=context;                              // It stays. The writers reach nothing but this memory
    }
    lck_mtx_unlock(&hakios_smmu_lock);
    printf("CORAL CAMERA %u MB for frames, context %u, entry %u: %s\n",FRAME_ROOM>>20,frame_number,frame_match,ok ? "ready" : "NOT TO BE HAD");
    return ok;
}

static bool cam_busy,cam_stop;

static bool cam_ready(void)
{
    for (unsigned i=0;i<sizeof(cam_maps)/sizeof(cam_maps[0]);i++)
        if (!cam_maps[i].to && !(cam_maps[i].to=ml_io_map(cam_maps[i].at,cam_maps[i].bytes))) return false;
    return cam_arb.core || hakios_spmi_map(&cam_arb);
}
// ---- a picture ------------------------------------------------------------------
// Which receiver each is on (csiphy-sd-index), four pixels in one where it can, how
// its gain counts, and how it reads every pixel by itself. The receiver settles as the phone's own files say.
static const struct { uint8_t phy,mode,whole; uint16_t gain; } cam_use[3]={{1,8,0,512},{0,6,0,1024},{2,3,0,1024}};
static uint32_t *cam_picture;
static uint32_t cam_wide,cam_high;
static LCK_GRP_DECLARE(cam_group,"coral camera");
static LCK_MTX_DECLARE(cam_lock,&cam_group);

static unsigned cam_faults(void)
{
    uint32_t f=rd(frame_context+SMMU_CB_FSR);
    if (f&SMMU_FSR_ALL) printf("CORAL CAMERA the memory was refused: %#x at %#llx\n",f,(uint64_t)rd(frame_context+SMMU_CB_FAR+4)<<32|rd(frame_context+SMMU_CB_FAR));
    wr(frame_context+SMMU_CB_FSR,f);
    return f&SMMU_FSR_ALL;
}
// Lines of light and the gain, for the frames after the next.
static bool cam_expose(struct coral_cam *cam,const struct coral_cam_table *t,unsigned lines,unsigned gain,unsigned frame)
{
    // The frame's length by itself: inside the group the sensors read it back but do not use it.
    return coral_cam_write(cam,t,0x340,(uint16_t)frame,2) && coral_cam_write(cam,t,0x104,1,1) && coral_cam_write(cam,t,0x202,(uint16_t)lines,2) &&
           coral_cam_write(cam,t,0x204,(uint16_t)gain,2) && coral_cam_write(cam,t,0x104,0,1);
}
static enum coral_cap_code cam_photo(struct coral_cam *cam,const struct coral_cam_table *t,unsigned phy,unsigned number,uint32_t focus,bool raw)
{
    static struct coral_cap cap;
    static const uint8_t tries[]={0,18,22,26,10,32};        // Of the receiver's settling. 0: the phone's own
    const struct coral_cam_mode *m=&t->modes[number];
    const uint32_t bytes=coral_cap_stride(m->width)*m->height;
    cap=(struct coral_cap){.io=&cam_io.io,.phy=phy};
    if (bytes>FRAME_ROOM || !cam_memory()) return CAP_MEMORY;
    if (!cam_votes()) return CAP_POWER;
    enum coral_cap_code e=cap_clocks_up(&cap);
    if (!e && !(coral_cam_writes(cam,t,t->init,t->init_count) && coral_cam_writes(cam,t,m->writes,m->count))) e=CAP_SENSOR;
    unsigned lines=m->frame>40 ? (m->frame-20)/2 : 500,gain=0x80;
    static struct coral_lens lens;
    if (!e) (void)coral_lens_on(&lens,cam,t,focus);         // Where the live picture had it
    for (unsigned n=0;!e && n<sizeof(tries);n++) {
        unsigned settle=tries[n] ? tries[n] : m->settle,got=0;
        memset((void *)frame_at,0xa5,bytes);
        hakios_cache_flush(frame_at,frame_at+bytes);
        cap_phy_up(&cap,m->lanes,settle);
        if (!cap_csid_up(&cap,m->lanes)) { e=CAP_CSID_RESET; break; }
        if ((e=cap_ife_up(&cap,FRAME_AT))) break;
        if (!cam_expose(cam,t,lines,gain,m->frame) || !coral_cam_writes(cam,t,t->on,t->on_count)) { e=CAP_SENSOR; break; }
        for (unsigned round=0;round<8;round++) {
            unsigned i=0;
            while (i<4 && cap_frame(&cap,FRAME_AT,300)) i++;
            got+=i;
            if (i<4) break;
            hakios_cache_invalidate(frame_at,frame_at+bytes);
            uint64_t sum=0;
            uint32_t count=0,stride=coral_cap_stride(m->width);
            for (uint32_t y=0;y<m->height;y+=17) for (uint32_t x=0;x<m->width;x+=17,count++) sum+=cap_pixel((const uint8_t *)frame_at+y*stride,x);
            unsigned mean=(unsigned)(sum/count);
            printf("CORAL CAMERA %s light %u of 1023 with %u lines, gain %#x\n",t->name,mean,lines,gain);
            if (mean>=150 && mean<=420) break;
            // Twice or half the light. The lines first, then the gain of 512/(512-n).
            if (mean<150) { if (lines*2<m->frame-20u) lines*=2; else if (lines<m->frame-20u) lines=m->frame-20u; else if (gain<0x1c0) gain=(512+gain)/2; else break; }
            else if (gain>0x20) gain=gain>0x80 ? 0x80 : 0; else if (lines>16) lines/=3; else break;
            if (!cam_expose(cam,t,lines,gain,m->frame)) break;
        }
        printf("CORAL CAMERA %s settle %u: %u frames, packets %#x, bad %#x and %#x, receiver %#x, path %#x, writer %#x/%#x\n",t->name,settle,got,
               cam_get(CAP_CSID+0x160),cam_get(CAP_CSID+0x164),cam_get(CAP_CSID+0x168),cam_get(CAP_CSID+0x20),cam_get(CAP_CSID+0x40),
               cam_get(CAP_IFE+0x2060),cam_get(CAP_IFE+0x7c));
        (void)cam_faults();
        // The camera first, then what listens to it.
        (void)coral_cam_writes(cam,t,t->off,t->off_count);
        cam_nap(80000);
        if (!cap_stop(&cap)) { e=CAP_STUCK; break; }
        if (got) break;
        if (n+1==sizeof(tries)) e=CAP_NO_FRAME;
    }
    if (e) printf("CORAL CAMERA %s stopped: %s at %#x\n",t->name,coral_cap_words[e],cap.detail);
    if (e==CAP_STUCK) return e;                             // Its clocks and memory stay for it
    if (!cap_stop(&cap)) return CAP_STUCK;
    coral_lens_off(&lens);
    cap_clocks_down(&cap);
    if (e) return e;
    hakios_cache_invalidate(frame_at,frame_at+bytes);
    lck_mtx_lock(&cam_lock);
    if (cam_picture) kfree_data(cam_picture,(size_t)cam_wide*cam_high*4);
    cam_wide=m->width/2;
    cam_high=raw ? m->height : m->height/2;
    cam_picture=kalloc_data((size_t)cam_wide*cam_high*4,Z_WAITOK);
    unsigned light=0;
    if (cam_picture && raw) coral_cap_pairs((const uint8_t *)frame_at,m->width,m->height,cam_picture);
    else if (cam_picture) light=coral_cap_develop((const uint8_t *)frame_at,m->width,m->height,m->order,cam_picture);
    if (!cam_picture) cam_wide=cam_high=0;
    lck_mtx_unlock(&cam_lock);
    printf("CORAL CAMERA %s PICTURE %u x %u%s, green %u of 959, %u lines, gain %#x\n",t->name,cam_wide,cam_high,raw ? " raw" : "",light,lines,gain);
    return cam_wide ? CAP_OK : CAP_MEMORY;
}
// The last picture, for the cable. The caller copies it while it holds the lock.
bool coral_camera_picture(bool (*take)(const uint32_t *pixels,uint32_t wide,uint32_t high));
bool coral_camera_picture(bool (*take)(const uint32_t *pixels,uint32_t wide,uint32_t high))
{
    lck_mtx_lock(&cam_lock);
    bool ok=cam_picture && take(cam_picture,cam_wide,cam_high);
    lck_mtx_unlock(&cam_lock);
    return ok;
}

// ---- live, for iOS ----------------------------------------------------------------
// /dev/hakios-camera as HakiOS's own driver has it (sys/board/camera.h): the camera is
// on from the first read to the last close, or until nobody has read for a while.
enum { TELE_CLOSER=1630, LIVE_REST_MS=3000, LIVE_FRAME_MS=1500, LIVE_WHOLE_MS=3000, LIVE_FAR=FRAME_ROOM/RING };
static struct {
    struct coral_ring ring;
    struct { uint64_t time; struct coral_exposure as; uint32_t focus; } frame[RING];
    struct coral_exposure ask;
    uint32_t focus,lens[3];                     // Asked for, and where each camera was left
    unsigned camera,opens,failures;             // Of the three, open files, starts gone wrong in a row
    unsigned last;                              // The camera before, and the light each had
    struct { struct coral_exposure as; uint32_t ns; } kept[3];
    bool wanted,streaming,asked,thread,move;
    bool whole,is_whole;                        // Every pixel by itself: asked for, and what the frames are
    uint64_t read_at,seen;
    unsigned readers;
} live;
static uint64_t live_ms(void)
{
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
    return ns/NSEC_PER_MSEC;
}
static const struct coral_cam_mode *live_mode(unsigned n,bool whole) { return &coral_cam_tables[n].modes[whole ? cam_use[n].whole : cam_use[n].mode]; }
static uint32_t live_least(const struct coral_cam_mode *m) { return coral_frame_least(m->frame,m->fps1000); }
static uint32_t live_line_ns(const struct coral_cam_mode *m) { return coral_line_ns(m->frame,m->fps1000); }

// Between a photograph's frames, with every pixel by itself, and the moving picture's, where four
// are one. Supplies, clocks and the lens stay as they are, so it takes a tenth of a second.
static enum coral_cap_code live_change(struct coral_cam *cam,struct coral_cap *cap,unsigned n,bool whole,struct coral_exposure *now)
{
    enum { LINES=7<<10 };                                   // The receiver's marks: a line's begin, its end, a frame's begin
    const struct coral_cam_table *t=&coral_cam_tables[n];
    const struct coral_cam_mode *from=live_mode(n,!whole),*to=live_mode(n,whole);
    enum coral_cap_code e;
    if (coral_cap_stride(to->width)*to->height>LIVE_FAR) return CAP_MEMORY;
    if (!coral_cam_writes(cam,t,t->off,t->off_count)) return CAP_SENSOR;
    // It may still read a frame out.
    for (unsigned quiet=0,ms=0;quiet<3 && ms<300;ms+=2) {
        cam_put(CAP_CSID+0x48,0x7fff);
        cam_put(CAP_CSID+0x80,1);
        cam_nap(2000);
        quiet=cam_get(CAP_CSID+0x40)&LINES ? 0 : quiet+1;
    }
    if (!cap_stop(cap)) return CAP_STUCK;
    if (!coral_cam_change(cam,t,from,to)) return CAP_SENSOR;
    cap_phy_up(cap,to->lanes,to->settle);
    if (!cap_csid_up(cap,to->lanes)) return CAP_CSID_RESET;
    lck_mtx_lock(&cam_lock);
    // Who reads a frame of the old kind reads it to its end first.
    while (live.readers) (void)msleep(&live.readers,&cam_lock,PZERO,"coral camera",NULL);
    coral_ring_start(&live.ring);
    live.seen=0;
    live.is_whole=whole;
    live.asked=false;
    *now=coral_exposure(coral_exposure_carry(*now,live_line_ns(from),live_line_ns(to),4),live_least(to));
    lck_mtx_unlock(&cam_lock);
    if ((e=cap_ife_up(cap,FRAME_AT))) return e;
    return cam_expose(cam,t,now->lines,coral_gain_code(now->gain,cam_use[n].gain),now->frame) && coral_cam_writes(cam,t,t->on,t->on_count) ? CAP_OK : CAP_SENSOR;
}

static enum coral_cap_code live_run(struct coral_cam *cam,struct coral_cap *cap,struct coral_lens *lens,unsigned n)
{
    const struct coral_cam_table *t=&coral_cam_tables[n];
    const struct coral_cam_mode *m=live_mode(n,false);
    const uint32_t bytes=coral_cap_stride(m->width)*m->height;
    uint32_t least=live_least(m);
    bool whole=false;
    *cap=(struct coral_cap){.io=&cam_io.io,.phy=cam_use[n].phy};
    if (bytes>LIVE_FAR || !cam_memory()) return CAP_MEMORY;
    if (!cam_votes()) return CAP_POWER;
    enum coral_cap_code e=cap_clocks_up(cap);
    if (e) return e;
    if (!coral_cam_writes(cam,t,t->init,t->init_count) || !coral_cam_writes(cam,t,m->writes,m->count)) return CAP_SENSOR;
    cap_phy_up(cap,m->lanes,m->settle);
    if (!cap_csid_up(cap,m->lanes)) return CAP_CSID_RESET;
    if ((e=cap_ife_up(cap,FRAME_AT))) return e;
    lck_mtx_lock(&cam_lock);
    coral_ring_start(&live.ring);
    live.seen=0;
    live.is_whole=false;
    struct coral_exposure now=coral_exposure(live.asked ? live.ask : (struct coral_exposure){.lines=least/2,.gain=GAIN_ONE*2},least),next=now;
    live.asked=false;
    // Between the two rear lenses the light stays. The tele has half as much of it (f/2.4 and f/1.7).
    // Else each camera begins with what it had when it was last on.
    if (n<2 && live.last==1-n && live.kept[1-n].as.lines)
        now=next=coral_exposure(coral_exposure_carry(live.kept[1-n].as,live.kept[1-n].ns,live_line_ns(m),n ? 8 : 2),least);
    else if (live.kept[n].as.lines) now=next=coral_exposure(live.kept[n].as,least);
    live.streaming=live.camera==n;
    live.read_at=live_ms();
    lck_mtx_unlock(&cam_lock);
    // The lens first: its chip takes its time, and from the first frame on the writer wants
    // an address for each. Without one it stops and never says so.
    bool lit=coral_lens_on(lens,cam,t,live.lens[n]);
    uint64_t last=live_ms(),begun=last,next_at=0,whole_at=0;
    if (!cam_expose(cam,t,now.lines,coral_gain_code(now.gain,cam_use[n].gain),now.frame) || !coral_cam_writes(cam,t,t->on,t->on_count)) return CAP_SENSOR;
    printf("CORAL CAMERA %s live, %u x %u, lens %s%s\n",t->name,m->width,m->height,lit ? "moves" : "stays",lens->steady ? ", steadied" : "");
    for (;;) {
        cam_nap(1000);
        bool ended=cam_get(CAP_IFE+0x2060)&1,ask=false,move=false;
        uint64_t ms=live_ms();
        lck_mtx_lock(&cam_lock);
        if (ended) {
            cam_put(CAP_IFE+0x2054,1);
            cam_put(CAP_IFE+0x2068,1);
            last=ms;
            int at=coral_ring_ended(&live.ring);
            cam_put(CAP_IFE+0x2214,FRAME_AT+(uint32_t)live.ring.writing*LIVE_FAR);
            cam_put(CAP_IFE+0x4ac,2);
            if (next_at && live.ring.done>=next_at) { now=next; next_at=0; }
            if (at>=0) {
                live.frame[at].time=mach_absolute_time();
                live.frame[at].as=now;
                live.frame[at].focus=lens->at;
                wakeup(&live.ring);
            }
            ask=live.asked && !next_at;
            if (ask) { next=coral_exposure(live.ask,least); live.asked=false; }
            move=live.move && lens->on;
            live.move=false;
        }
        bool more=live.opens && live.camera==n && ms-live.read_at<LIVE_REST_MS;
        uint64_t done=live.ring.done,lost=live.ring.lost;
        uint32_t to=live.focus;
        if (whole && ms-whole_at>LIVE_WHOLE_MS) live.whole=false;       // Who asked for it is gone
        const bool change=ended && more && live.whole!=whole;           // Right after a frame, where there is a pause
        lck_mtx_unlock(&cam_lock);
        if (!more) {
            live.last=n;
            live.kept[n].ns=live_line_ns(live_mode(n,false));
            live.kept[n].as=coral_exposure_carry(now,live_line_ns(m),live.kept[n].ns,4);
            printf("CORAL CAMERA %s rests after %llu frames in %llu ms, %llu lost\n",t->name,done,ms-begun,lost);
            return CAP_OK;
        }
        if (ms-last>LIVE_FRAME_MS) {
            printf("CORAL CAMERA %s: %llu frames, %llu lost, packets %#x, bad %#x and %#x, receiver %#x, path %#x, writer %#x/%#x\n",t->name,done,lost,
                   cam_get(CAP_CSID+0x160),cam_get(CAP_CSID+0x164),cam_get(CAP_CSID+0x168),cam_get(CAP_CSID+0x20),cam_get(CAP_CSID+0x40),
                   cam_get(CAP_IFE+0x2060),cam_get(CAP_IFE+0x7c));
            (void)cam_faults();
            return CAP_NO_FRAME;
        }
        if (ended && done%30==0 && cam_faults()) return CAP_MEMORY;
        if (change) {
            whole=!whole;
            if ((e=live_change(cam,cap,n,whole,&now))) return e;
            m=live_mode(n,whole);
            least=live_least(m);
            next=now;
            next_at=0;
            last=whole_at=live_ms();
            printf("CORAL CAMERA %s %u x %u after %llu ms\n",t->name,m->width,m->height,last-ms);
            continue;
        }
        if (ask && (next.lines!=now.lines || next.gain!=now.gain || next.frame!=now.frame)) {
            if (!cam_expose(cam,t,next.lines,coral_gain_code(next.gain,cam_use[n].gain),next.frame)) return CAP_SENSOR;
            next_at=done+3;                                // The frame that runs is read out, the one after exposes
        }
        if (move) (void)coral_lens_focus(lens,to);
    }
}
static void live_thread(__unused void *arg,__unused wait_result_t r)
{
    static struct coral_cam cam;
    static struct coral_cap cap;
    static struct coral_lens lens;
    for (;;) {
        lck_mtx_lock(&cam_lock);
        while (!live.wanted) (void)msleep(&live.wanted,&cam_lock,PZERO,"coral camera",NULL);
        live.wanted=false;
        unsigned n=live.camera;
        lck_mtx_unlock(&cam_lock);
        if (cam_stop || !cam_ready() || __atomic_exchange_n(&cam_busy,true,__ATOMIC_ACQ_REL)) { cam_nap(100000); continue; }
        const struct coral_cam_table *t=&coral_cam_tables[n];
        lens=(struct coral_lens){.at=LENS_NONE};
        enum coral_cam_code c=coral_cam_on(&cam,&cam_io,t);
        enum coral_cap_code e=c ? CAP_SENSOR : live_run(&cam,&cap,&lens,n);
        // The camera first, then what listens to it, and the memory only when nothing can write there.
        if (!c) {
            (void)coral_cam_writes(&cam,t,t->off,t->off_count);
            if (lens.on) live.lens[n]=lens.at;
            coral_lens_off(&lens);
            cam_nap(80000);
            if (!cap_stop(&cap)) e=CAP_STUCK;
        }
        if (e) printf("CORAL CAMERA %s stopped: %s at %#x, power %u\n",t->name,coral_cap_words[e],cap.detail,c);
        if (e!=CAP_STUCK) {
            if (!c) cap_clocks_down(&cap);
            if (cam.wiring && cam_down(&cam,t)==CAM_NOT_BACK) cam_stop=true;
        } else cam_stop=true;
        lck_mtx_lock(&cam_lock);
        live.streaming=false;
        while (live.readers) (void)msleep(&live.readers,&cam_lock,PZERO,"coral camera",NULL);
        live.failures=e ? live.failures+1 : 0;
        if (e) live.whole=false;                            // A next start is an ordinary one
        wakeup(&live.ring);
        lck_mtx_unlock(&cam_lock);
        __atomic_store_n(&cam_busy,false,__ATOMIC_RELEASE);
    }
}

static int live_open(__unused dev_t dev,__unused int flags,__unused int type,__unused struct proc *p)
{
    lck_mtx_lock(&cam_lock);
    int error=cam_stop ? EIO : 0;
    if (!error && !live.thread) {
        thread_t t;
        if (kernel_thread_start(live_thread,NULL,&t)==KERN_SUCCESS) { thread_deallocate(t); live.thread=true; }
        else error=ENOMEM;
    }
    if (!error) { live.opens=1; live.failures=0; live.whole=false; }
    lck_mtx_unlock(&cam_lock);
    return error;
}
// The last one that had it open
static int live_close(__unused dev_t dev,__unused int flags,__unused int type,__unused struct proc *p)
{
    lck_mtx_lock(&cam_lock);
    live.opens=0;
    live.wanted=false;
    lck_mtx_unlock(&cam_lock);
    return 0;
}
static int live_read(__unused dev_t dev,struct uio *uio,__unused int flags)
{
    uint64_t since=live_ms();
    int at,error;
    lck_mtx_lock(&cam_lock);
    for (;;) {
        live.read_at=live_ms();
        if (cam_stop || live.failures>=3) { lck_mtx_unlock(&cam_lock); return EIO; }
        if (live.streaming && (at=coral_ring_take(&live.ring,live.seen))>=0) break;
        if (live.read_at-since>(live.streaming ? 3000u : 15000u)) { lck_mtx_unlock(&cam_lock); return EAGAIN; }
        if (!live.streaming && !live.wanted) { live.wanted=true; wakeup(&live.wanted); }
        struct timespec ts={0,100*NSEC_PER_MSEC};
        error=msleep(&live.ring,&cam_lock,PZERO|PCATCH,"coral camera",&ts);
        if (error && error!=EWOULDBLOCK) { lck_mtx_unlock(&cam_lock); return error; }
    }
    // A reader that wants only the header leaves the frame for the next read.
    const bool whole=uio_resid(uio)>(user_ssize_t)sizeof(struct hakios_camera_frame);
    const struct coral_cam_table *t=&coral_cam_tables[live.camera];
    const struct coral_cam_mode *m=live_mode(live.camera,live.is_whole);
    const uint32_t least=live_least(m);
    struct hakios_camera_frame f={
        .magic=HAKIOS_CAMERA_MAGIC, .header_bytes=sizeof(f), .width=m->width, .height=m->height, .stride=coral_cap_stride(m->width),
        .format=1, .bayer=3u-m->order, .black=64, .sequence=live.ring.place[at].sequence, .time=live.frame[at].time,
        .exposure_lines=live.frame[at].as.lines, .line_ns=live_line_ns(m), .gain=live.frame[at].as.gain, .gain_unity=GAIN_ONE,
        .gain_max=GAIN_MOST, .frame_lines=live.frame[at].as.frame, .frame_lines_min=least, .frame_lines_max=least*4,
        .margin=EXPOSE_MARGIN, .sensor=live.camera, .focus=live.frame[at].focus, .darwin_back=0, .darwin_front=2,
        // The second lens on the back: its number plus one, and how much closer it is, in thousandths (user/camera.patch).
        .unused=live.camera<2 ? 2 : 0, .reserved=live.camera<2 ? TELE_CLOSER : 0,
    };
    strlcpy(f.chip,t->name,sizeof(f.chip));
    if (whole) live.seen=f.sequence;
    live.readers++;
    lck_mtx_unlock(&cam_lock);
    error=uiomove((caddr_t)&f,(int)MIN((user_ssize_t)sizeof(f),uio_resid(uio)),uio);
    if (!error && uio_resid(uio)>0) {
        const vm_offset_t from=frame_at+(vm_offset_t)at*LIVE_FAR;
        const uint32_t bytes=(uint32_t)MIN((uint64_t)f.stride*f.height,(uint64_t)uio_resid(uio));
        hakios_cache_flush(from,from+bytes);                // The writer goes past the processor's caches
        error=uiomove((caddr_t)from,(int)bytes,uio);
    }
    lck_mtx_lock(&cam_lock);
    coral_ring_give(&live.ring,at);
    live.read_at=live_ms();
    if (!--live.readers) wakeup(&live.readers);
    lck_mtx_unlock(&cam_lock);
    return error;
}
static int live_write(__unused dev_t dev,struct uio *uio,__unused int flags)
{
    struct hakios_camera_command c;
    if (uio_resid(uio)<(user_ssize_t)sizeof(c)) return EINVAL;
    int error=uiomove((caddr_t)&c,sizeof(c),uio);
    if (error) return error;
    if (c.command!=HAKIOS_CAMERA_EXPOSURE && c.command!=HAKIOS_CAMERA_FOCUS && (c.command!=HAKIOS_CAMERA_SENSOR || c.a>=3 ||
        (c.b!=~0u && c.b!=cam_use[c.a].whole))) return EINVAL;
    lck_mtx_lock(&cam_lock);
    if (c.command==HAKIOS_CAMERA_EXPOSURE) {
        live.ask=(struct coral_exposure){.lines=c.a,.gain=c.b,.frame=c.c};
        live.asked=true;
    } else if (c.command==HAKIOS_CAMERA_FOCUS) {
        live.focus=c.a;
        live.move=true;
    } else if (live.camera!=c.a) {
        live.camera=c.a;
        live.asked=live.move=false;
        live.streaming=false;                               // Nobody takes the old one's frames for the new one's
        live.failures=0;
        live.whole=c.b!=~0u;
    } else live.whole=c.b!=~0u;
    lck_mtx_unlock(&cam_lock);
    return 0;
}
static const struct cdevsw live_switch={
    .d_open=live_open,.d_close=live_close,.d_read=live_read,.d_write=live_write,.d_ioctl=eno_ioctl,.d_stop=eno_stop,.d_reset=eno_reset,
    .d_select=eno_select,.d_mmap=eno_mmap,.d_strategy=eno_strat,
};
// ---- the flashlight --------------------------------------------------------------
// /dev/hakios-torch as HakiOS has it: a level of 0 to 1000 is written, what is lit is read.
// Above that, to 3000, is the light for one photograph.
static struct coral_torch torch;
static uint32_t torch_level;
static bool torch_runs;
static LCK_MTX_DECLARE(torch_lock,&cam_group);
static int torch_channel[2]={-1,-1};                        // The flash part and the thermometer of PM8150L
static vm_offset_t torch_write;
static bool torch_read_at(int channel,uint8_t reg,uint8_t *v)
{
    hakios_spmi_lock();
    const char *problem=channel<0 ? "none" : hakios_spmi_read(hakios_spmi_observer(&cam_arb,(uint32_t)channel),reg,v,1);
    hakios_spmi_unlock();
    return !problem;
}
static bool torch_get(uint8_t reg,uint8_t *v) { return torch_read_at(torch_channel[0],reg,v); }
static bool torch_heat(uint8_t reg,uint8_t *v) { return torch_read_at(torch_channel[1],reg,v); }
static bool torch_put(uint8_t reg,uint8_t v)
{
    hakios_spmi_lock();
    const char *problem=hakios_spmi_write(torch_write,reg,v);
    hakios_spmi_unlock();
    return !problem;
}
static const struct coral_torch_io torch_io={torch_get,torch_put,torch_heat};
static bool torch_ready(void)
{
    bool ours=false,ignored=false;
    if (torch.found) return true;
    if (!cam_ready()) return false;
    torch_channel[0]=hakios_spmi_find(&cam_arb,0x5d3,&ours);
    torch_channel[1]=hakios_spmi_find(&cam_arb,0x424,&ignored);
    if (torch_channel[0]<0 || !ours || torch_channel[1]<0) return false;
    torch_write=ml_io_map(0x0c600000UL+ARB_WRITE_CHANNEL*(unsigned)torch_channel[0],ARB_WRITE_SIZE);
    return torch_write && coral_torch_find(&torch,&torch_io);
}
// Lives while there is light, and looks after it.
static void torch_thread(__unused void *arg,__unused wait_result_t r)
{
    bool more=true;
    while (more) {
        lck_mtx_lock(&torch_lock);
        torch_level=coral_torch_allowed(&torch,torch_level,live_ms());
        bool ok=coral_torch_set(&torch,torch_level) && (!torch.lit || coral_torch_well(&torch));
        if (!ok) { printf("CORAL CAMERA the flashlight stays off: %s\n",torch.why); torch_level=0; }
        more=torch.lit;
        if (!more) torch_runs=false;
        lck_mtx_unlock(&torch_lock);
        if (more) cam_nap(100000);
    }
    thread_terminate(current_thread());
}
static int torch_dev_write(__unused dev_t dev,struct uio *uio,__unused int flags)
{
    uint32_t to;
    if (uio_resid(uio)!=(user_ssize_t)sizeof(to)) return EINVAL;
    int error=uiomove((caddr_t)&to,sizeof(to),uio);
    if (error) return error;
    lck_mtx_lock(&torch_lock);
    if (!torch_ready() || torch.broken) error=EIO;
    else {
        torch_level=coral_torch_allowed(&torch,to,live_ms());
        if (torch_runs) (void)coral_torch_set(&torch,torch_level);
        else if (torch_level) {
            thread_t t;
            if (kernel_thread_start(torch_thread,NULL,&t)==KERN_SUCCESS) { thread_deallocate(t); torch_runs=true; }
            else error=ENOMEM;
        }
    }
    lck_mtx_unlock(&torch_lock);
    return error;
}
static int torch_dev_read(__unused dev_t dev,struct uio *uio,__unused int flags)
{
    uint32_t is=torch.level;
    return uiomove((caddr_t)&is,(int)MIN((user_ssize_t)sizeof(is),uio_resid(uio)),uio);
}
static int torch_dev_open(__unused dev_t dev,__unused int flags,__unused int type,__unused struct proc *p) { return 0; }
static const struct cdevsw torch_switch={
    .d_open=torch_dev_open,.d_close=torch_dev_open,.d_read=torch_dev_read,.d_write=torch_dev_write,.d_ioctl=eno_ioctl,.d_stop=eno_stop,
    .d_reset=eno_reset,.d_select=eno_select,.d_mmap=eno_mmap,.d_strategy=eno_strat,
};

// iOS looks for cameras once, when its camera service starts.
void coral_camera_init(void);
void coral_camera_init(void)
{
    int major=cdevsw_add(-1,&live_switch);
    if (major<0 || !devfs_make_node(makedev(major,0),DEVFS_CHAR,UID_ROOT,GID_WHEEL,0666,"hakios-camera")) printf("CORAL CAMERA has no device\n");
    major=cdevsw_add(-1,&torch_switch);
    if (major<0 || !devfs_make_node(makedev(major,0),DEVFS_CHAR,UID_ROOT,GID_WHEEL,0666,"hakios-torch")) printf("CORAL CAMERA has no flashlight\n");
}

static void cam_work(void *arg,__unused wait_result_t r)
{
    static const char *const words[]={"ok","unknown","regulator silent","regulator write","voltage","supply in use","no reset line",
        "no bus clock","no power domain","clock in use","no clock","camera silent","wrong id","NOT PUT BACK"};
    static struct coral_cam cam;
    unsigned what=(unsigned)(uintptr_t)arg;
    if (!cam_ready()) printf("CORAL CAMERA cannot reach its registers\n");
    else if (what==1) {
        uint8_t on[5]={0};
        enum coral_cam_code e=coral_cam_pmic(&cam,&cam_io,on);
        printf("CORAL CAMERA regulator: %s, id %02x, switches %02x %02x %02x %02x %02x, detail %x\n",words[e],cam.pmic_id,
               on[0],on[1],on[2],on[3],on[4],cam.detail);
        cam_stop=e==CAM_NOT_BACK;
    } else if (what>=6) {
        const unsigned n=(what-6)%3;
        const struct coral_cam_table *t=&coral_cam_tables[n];
        enum coral_cam_code e=coral_cam_on(&cam,&cam_io,t);
        enum coral_cap_code p=CAP_OK;
        if (e) printf("CORAL CAMERA %s: %s, detail %x\n",t->name,words[e],cam.detail);
        else p=cam_photo(&cam,t,cam_use[n].phy,cam_use[n].mode,live.lens[n],what>=9);
        cam_stop=p==CAP_STUCK || (cam.wiring && cam_down(&cam,t)==CAM_NOT_BACK);
        if (cam_stop) printf("CORAL CAMERA does nothing more in this start\n");
        printf("CORAL CAMERA %s done\n",t->name);
    } else for (unsigned i=0;i<sizeof(coral_cam_tables)/sizeof(coral_cam_tables[0]) && !cam_stop;i++) {
        if (what!=5 && what!=i+2) continue;
        enum coral_cam_code e=coral_cam_identify(&cam,&cam_io,&coral_cam_tables[i]);
        printf("CORAL CAMERA %s: %s, id %03x, regulator %02x, detail %x\n",coral_cam_tables[i].name,words[e],cam.id,cam.pmic_id,cam.detail);
        // What did not go back stays as it is. Nothing is tried on top of it.
        cam_stop=e==CAM_NOT_BACK;
    }
    __atomic_store_n(&cam_busy,false,__ATOMIC_RELEASE);
    thread_terminate(current_thread());
}

// From coral_media.h: 1 the regulator alone, 2 the wide camera, 3 the tele, 4
// the front one, 5 all three. 6 to 8 a picture from one of them, 9 to 11 as the
// sensor gives it.
bool coral_camera_run(unsigned what);
bool coral_camera_run(unsigned what)
{
    thread_t t;
    if (!what || what>11 || cam_stop || __atomic_exchange_n(&cam_busy,true,__ATOMIC_ACQ_REL)) return false;
    if (kernel_thread_start(cam_work,(void *)(uintptr_t)what,&t)!=KERN_SUCCESS) {
        __atomic_store_n(&cam_busy,false,__ATOMIC_RELEASE);
        return false;
    }
    thread_deallocate(t);
    return true;
}
#endif
