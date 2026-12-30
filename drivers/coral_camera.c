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
#include <kern/kalloc.h>
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>
#include <mach/vm_param.h>
#include "coral_camera.h"
#include "coral_capture.h"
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
extern void hakios_rpmh_lock(void),hakios_rpmh_unlock(void);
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
    vm_offset_t tcs=rsc+b->rpmh.tcs_offset;
    hakios_rpmh_lock();
    vm_offset_t set=tcs+672;                                // The second one for requests made at once
    bool ok=rd(set+0x18)!=0;
    if (ok) {
        wr(tcs+8,2);
        for (unsigned i=0;i<3;i++) {
            wr(set+0x30+20*i,8u|1u<<8|1u<<16);
            wr(set+0x34+20*i,to[i]);
            wr(set+0x38+20*i,value[i]);
        }
        wr(set+0x10,7);
        wr(set+0x1c,7);
        wr(set+0x14,rd(set+0x14)&~(1u<<24));
        wr(set+0x14,rd(set+0x14)|1u<<16);
        wr(set+0x14,rd(set+0x14)|1u<<24);
        ok=false;
        for (unsigned i=0;i<2000 && !ok;i++) {
            ok=rd(tcs+4)&2;
            if (!ok) delay(50);
        }
        wr(tcs+8,2);
        wr(set+0x14,rd(set+0x14)&~(1u<<24|1u<<16));
        wr(set+0x1c,0);
    }
    hakios_rpmh_unlock();
    done=ok;
    printf("CORAL CAMERA memory rail at step %u and 1200 mV: %s\n",at,ok ? "on" : "NO ANSWER");
    return ok;
}

// ---- memory the cameras may write to -------------------------------------------
extern lck_mtx_t hakios_smmu_lock;
enum { FRAME_AT=0x40000000, FRAME_ROOM=24<<20 };            // As the writer sees it. Room for the largest sensor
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
static bool cam_expose(struct coral_cam *cam,const struct coral_cam_table *t,unsigned lines,unsigned gain)
{
    return coral_cam_write(cam,t,0x104,1,1) && coral_cam_write(cam,t,0x202,(uint16_t)lines,2) &&
           coral_cam_write(cam,t,0x204,(uint16_t)gain,2) && coral_cam_write(cam,t,0x104,0,1);
}
static enum coral_cap_code cam_photo(struct coral_cam *cam,const struct coral_cam_table *t,unsigned phy,unsigned number)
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
    for (unsigned n=0;!e && n<sizeof(tries);n++) {
        unsigned settle=tries[n] ? tries[n] : m->settle,got=0;
        memset((void *)frame_at,0xa5,bytes);
        hakios_cache_flush(frame_at,frame_at+bytes);
        cap_phy_up(&cap,m->lanes,settle);
        if (!cap_csid_up(&cap,m->lanes)) { e=CAP_CSID_RESET; break; }
        if ((e=cap_ife_up(&cap,FRAME_AT))) break;
        if (!cam_expose(cam,t,lines,gain) || !coral_cam_writes(cam,t,t->on,t->on_count)) { e=CAP_SENSOR; break; }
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
            if (!cam_expose(cam,t,lines,gain)) break;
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
    cap_clocks_down(&cap);
    if (e) return e;
    hakios_cache_invalidate(frame_at,frame_at+bytes);
    lck_mtx_lock(&cam_lock);
    if (cam_picture) kfree_data(cam_picture,(size_t)cam_wide*cam_high*4);
    cam_wide=m->width/2;
    cam_high=m->height/2;
    cam_picture=kalloc_data((size_t)cam_wide*cam_high*4,Z_WAITOK);
    unsigned light=cam_picture ? coral_cap_develop((const uint8_t *)frame_at,m->width,m->height,m->order,cam_picture) : 0;
    if (!cam_picture) cam_wide=cam_high=0;
    lck_mtx_unlock(&cam_lock);
    printf("CORAL CAMERA %s PICTURE %u x %u, green %u of 959\n",t->name,m->width/2,m->height/2,light);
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
        // Which receiver each is on (csiphy-sd-index), and four pixels in one where it can.
        static const uint8_t phy[3]={1,0,2},mode[3]={8,6,3};
        const struct coral_cam_table *t=&coral_cam_tables[what-6];
        enum coral_cam_code e=coral_cam_on(&cam,&cam_io,t);
        enum coral_cap_code p=CAP_OK;
        if (e) printf("CORAL CAMERA %s: %s, detail %x\n",t->name,words[e],cam.detail);
        else p=cam_photo(&cam,t,phy[what-6],mode[what-6]);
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
// the front one, 5 all three. 6 to 8 a picture from one of them.
bool coral_camera_run(unsigned what);
bool coral_camera_run(unsigned what)
{
    thread_t t;
    if (!what || what>8 || cam_stop || __atomic_exchange_n(&cam_busy,true,__ATOMIC_ACQ_REL)) return false;
    if (kernel_thread_start(cam_work,(void *)(uintptr_t)what,&t)!=KERN_SUCCESS) {
        __atomic_store_n(&cam_busy,false,__ATOMIC_RELEASE);
        return false;
    }
    thread_deallocate(t);
    return true;
}
#endif
