// SPDX-License-Identifier: MIT
// The kernel file itself, drivers/coral_adreno.c, on the same model. The
// kernel's own headers are empty here. tests/test_gpu.py makes them.
#include "gpu_model.h"

#define CORAL_GPU 1
typedef uintptr_t vm_offset_t,vm_size_t;
typedef uint64_t pmap_paddr_t;
typedef uint32_t ppnum_t;
typedef int kern_return_t,wait_result_t;
typedef void *thread_t,*event_t;
typedef void (*thread_continue_t)(void *,wait_result_t);
#undef __unused
#define __unused __attribute__((unused))
#define ENOMEM 12
#define PAGE_SIZE 16384u
#define PAGE_MASK 16383u
#define round_page(x) (((x)+PAGE_MASK)&~(uint64_t)PAGE_MASK)
#define trunc_page(x) ((x)&~(uint64_t)PAGE_MASK)
#define atop(x) ((x)>>14)
#define NSEC_PER_MSEC 1000000u
#define NSEC_PER_USEC 1000u
#define VM_WIMG_IO 7
enum { KERN_SUCCESS,KMA_DATA=1,KMA_ZERO=2,KMA_PERMANENT=4,VM_KERN_MEMORY_IOKIT=0,THREAD_UNINT=0,
       SCM_64=1<<30,SCM_SIP=2<<24,CTLFLAG_RW=0,CTLFLAG_RD=0,CTLFLAG_LOCKED=0,OID_AUTO=0,Z_WAITOK=0,Z_ZERO=0 };
#define LCK_GRP_DECLARE(a,b) int a
#define LCK_MTX_DECLARE(a,b) int a
#define lck_mtx_lock(l) assert(!(*(l))++)
#define lck_mtx_unlock(l) assert(*(l)&&!--(*(l)))
#define SYSCTL_DECL(x) extern int no_sysctl_
#define SYSCTL_UINT(...) extern int no_sysctl_
#define SYSCTL_PROC(...) extern int no_sysctl_
#define SYSCTL_HANDLER_ARGS (int *oidp,void *arg1,int arg2,void *req)
#define SYSCTL_OUT(req,p,n) ((void)(req),(void)(p),(void)(n),0)
#define panic(...) (fprintf(stderr,__VA_ARGS__),abort())
#define THREAD_CONTINUE_NULL 0

struct hakios_board { const char *name,*soc; };
bool hakios_gpu_ready(void);
static struct hakios_board board={"coral","sm8150"};
static const struct hakios_board *hakios_board(void) { return &board; }
static uint32_t boot_arg=0x1000;
static bool PE_parse_boot_argn(const char *name,void *to,size_t n)
{
    assert(!strcmp(name,"coral_gpu") && n==4);
    *(uint32_t *)to=boot_arg;
    return boot_arg!=0;
}

// One nanosecond per tick. Time only passes in pauses, and the governor's
// 10 ms sample comes with it.
static uint64_t nanos=1000000000;
static int hottest=450;
static bool sensor=true,governor=true;
void coral_gpu_heat_input(bool valid,int hottest);
static void pass(uint64_t ns)
{
    for (uint64_t end=nanos+ns;nanos<end;) {
        uint64_t next=(nanos/10000000+1)*10000000;
        if (next>end) { nanos=end; break; }
        nanos=next;
        if (governor) coral_gpu_heat_input(sensor,hottest);
    }
}
static uint64_t mach_absolute_time(void) { return nanos; }
static void absolutetime_to_nanoseconds(uint64_t t,uint64_t *ns) { *ns=t; }
static void delay(int us) { pass(1000ull*us); }
static void delay_for_interval(uint32_t n,uint32_t scale) { pass((uint64_t)n*scale); }
static void clock_interval_to_deadline(uint32_t n,uint32_t scale,uint64_t *d) { *d=nanos+(uint64_t)n*scale; }
static int assert_wait_deadline(event_t e,int i,uint64_t d) { (void)e; (void)i; pass(d-nanos); return 0; }
static void thread_block(int c) { (void)c; }
#define THREAD_AWAKENED 0
static unsigned wakes,cleared,quiet;
static int assert_wait_timeout(event_t e,int i,uint32_t n,uint64_t scale) { (void)i; assert(e && n==2); pass(n*scale); return 0; }
static void clear_wait(thread_t t,int why) { (void)t; (void)why; cleared++; }
static void thread_wakeup(event_t e) { assert(e); wakes++; }
static void thread_set_thread_name(thread_t t,const char *name) { (void)t; assert(name[0]); }
static int thread_soft_bind_pset_type(thread_t t,char kind) { (void)t; assert(kind=='E'); quiet++; return 0; }
// The GPU's line at the interrupt controller: SPI 300, level
static void (*line)(void *context,uint32_t intid);
static bool no_line,line_masked;
int gic_v3_spi_attach(uint32_t intid,bool edge,void (*handler)(void *,uint32_t),void *context);
int gic_v3_spi_attach(uint32_t intid,bool edge,void (*handler)(void *,uint32_t),void *context)
{
    assert(intid==332 && !edge && !context && handler);
    if (no_line) return 5;
    line=handler;
    line_masked=false;
    return 0;
}
void gic_v3_spi_mask(uint32_t intid);
void gic_v3_spi_mask(uint32_t intid) { assert(intid==332 && line); line_masked=true; }
void gic_v3_spi_unmask(uint32_t intid);
void gic_v3_spi_unmask(uint32_t intid) { assert(intid==332 && line && line_masked); line_masked=false; }
static thread_t current_thread(void) { return NULL; }
static int thread_terminate(thread_t t) { (void)t; return 0; }
static void thread_deallocate(thread_t t) { (void)t; }
static thread_continue_t worker;
static int kernel_thread_start(thread_continue_t f,void *arg,thread_t *t) { (void)arg; worker=f; *t=NULL; return 0; }
static void *kalloc_data(size_t n,int f) { (void)f; return calloc(1,n); }
static void kfree_data(void *p,size_t n) { (void)n; free(p); }
int hakios_gpu_memory_report(char *out,size_t room) { (void)out; (void)room; return 0; }

// Register windows keep their physical address. The rest is memory.
static uint32_t rd(vm_offset_t a)
{
    if (a==0x0c3f000c) return 0x85f00000;
    if (a==0x0c3f0010) return sizeof(database);
    if (a>=0x85f00000 && a<0x85f00000+sizeof(database)) return database[(a-0x85f00000)/4];
    return model_read((uint32_t)a);
}
static void wr(vm_offset_t a,uint32_t v) { model_write((uint32_t)a,v); }
static vm_offset_t ml_io_map(uint64_t pa,size_t n) { assert(n); return pa; }
pmap_paddr_t hakios_normal_nc_lo,hakios_normal_nc_hi;
static vm_offset_t ml_io_map_wcomb(uint64_t pa,size_t n)
{
    assert(pa==0xbc800000 && n==PRIV_META && hakios_normal_nc_lo==pa && hakios_normal_nc_hi==pa+n);
    return (vm_offset_t)private_ram;
}
static unsigned mapped,contiguous;
vm_offset_t ml_io_map_unmappable(vm_offset_t pa,vm_size_t n,unsigned flags)
{
    assert(flags==VM_WIMG_IO);
    mapped++;
    if (pa==0xbcbf0000) { assert(n==0x10000); return (vm_offset_t)metadata; }
    assert(pa==0x9a914000 && n==0x4000);
    return (vm_offset_t)region-0x1000;
}
void ml_io_unmap(vm_offset_t a,vm_size_t n) { (void)a; (void)n; assert(mapped--); }
static void *kernel_map;
static int kmem_alloc_contig(void *map,vm_offset_t *va,vm_size_t n,vm_offset_t mask,ppnum_t most,ppnum_t align,int f,int tag)
{
    (void)map; (void)mask; (void)most; (void)align; (void)f; (void)tag;
    *va=(vm_offset_t)(n==sizeof(tables) ? (void *)tables : (void *)pages);
    memset((void *)*va,0,n==sizeof(tables) ? n : sizeof(pages));
    ++contiguous;
    return KERN_SUCCESS;
}
static void kmem_free(void *map,vm_offset_t va,vm_size_t n) { (void)map; (void)va; (void)n; --contiguous; }
static uint64_t kvtophys(vm_offset_t va)
{
    if (va-(vm_offset_t)tables<sizeof(tables)) return TABLES_AT+(va-(vm_offset_t)tables);
    assert(va-(vm_offset_t)pages<sizeof(pages));
    return PAGES_AT+(va-(vm_offset_t)pages);
}
static void hakios_cache_clean(uintptr_t a,uintptr_t b) { assert(a<=b); }
static void hakios_cache_flush(uintptr_t a,uintptr_t b) { assert(a<=b); }
static void hakios_barrier(void) {}
static int coral_secure_mutex;
static int hakios_scm_call(uint64_t f,uint64_t args,uint64_t a,uint64_t b,uint64_t c,uint64_t *answer)
{
    assert((f&~UINT64_C(0xffff))==0x42000000);
    return model_secure((uint32_t)f&0xffff,(uint32_t)args,a,b,c,answer);
}

// The neighbours.
static bool metal,started,locked;
static unsigned painted;
void HakiosGPUStart(void) { assert(!metal); started=true; }
void hakios_gpu_stop(void);
void HakiosGPUStop(void) { hakios_gpu_stop(); }
bool MiniIOMobileFramebufferMetal(bool named) { metal=named; return true; }
void coral_gpu_paint(void) { ++painted; }
uint64_t coral_frame_at,coral_touch_ms;
static unsigned ram_level,ram_bin;
void coral_ram_gpu(unsigned level,unsigned bin) { ram_level=level; ram_bin=bin; }
bool coral_gpu_hung(void);
bool hakios_gpu_recover(void);
bool board_gpu_tick(bool (*tick)(void))
{
    if (locked) return true;
    if (coral_gpu_hung()) (void)hakios_gpu_recover();
    return tick();
}
#define coral_gpu_files image
static unsigned lost;
void coral_metal_lost(const char *why);
void coral_metal_lost(const char *why) { assert(why && *why); lost++; }
#include "../drivers/coral_adreno.c"

static void fresh(void)
{
    power_on();
    memset(&core,0,sizeof(core)); memset(&space,0,sizeof(space)); memset(&heat,0,sizeof(heat));
    memset(&load,0,sizeof(load)); memset(&deaths,0,sizeof(deaths)); memset(&view,0,sizeof(view));
    heat_at=moved_at=outer_at=coral_frame_at=coral_touch_ms=0;
    split=(struct coral_gpu_split){0};
    outer=CORAL_GPU_TOP;
    moved=recoveries=0;
    ready=named=deaf=metal=started=false;
    hottest=450;
    sensor=governor=true;
    boot_arg=0x1000;
    mapped=contiguous=0;
    worker=NULL;
}
static struct coral_gpu_view look(void) { struct coral_gpu_view v={0}; coral_gpu_view_copy(&v); return v; }
static void run(unsigned ms) { for (unsigned i=0;i<ms;i+=CORAL_GPU_TICK_MS) { pass(CORAL_GPU_TICK_MS*1000000); (void)board_gpu_tick(speed_tick); } }

int main(void)
{
    // Off for another board, a tree that differs, or no loader at all.
    fresh();
    board.name="flame";
    coral_gpu_init();
    assert(!view.step && !hw.polls);
    board.name="coral";
    const uint32_t trees[]={0,1,0x1001,0x1200};
    for (unsigned i=0;i<4;i++) {
        fresh();
        boot_arg=trees[i];
        coral_gpu_init();
        assert(look().failed==CORAL_STEP_TREE && look().detail==trees[i] && !hw.polls && !metal && !started);
    }
    // No governor, a dead sensor, too hot. Bounded, before any register.
    for (unsigned i=0;i<3;i++) {
        fresh();
        governor=i!=0;
        sensor=i!=1;
        hottest=i==2 ? 1100 : 450;
        uint64_t at=nanos;
        coral_gpu_init();
        assert(look().failed==CORAL_STEP_HEAT && !hw.polls && nanos-at<9000000000ull);
    }
    // Every broken part ends in the software renderer with the GPU parked.
    const int broken[]={NO_CX,SMR_DROPS,NO_RESULT,NO_ACK,NO_GX,NO_INIT,ZAP_INIT,ZAP_AUTH,NO_FENCE,LAST_PAGE};
    for (unsigned i=0;i<sizeof(broken)/sizeof(*broken);i++) {
        flaw=broken[i];
        fresh();
        coral_gpu_init();
        assert(look().failed>CORAL_STEP_HEAT && look().failed<CORAL_STEP_REACH && !hakios_gpu_ready());
        assert(!metal && !started && !worker && !mapped && !hw.running);
        assert(!hakios_normal_nc_lo && !hakios_normal_nc_hi);
        uint32_t word=1;
        uint64_t at=CORAL_GPU_VA;
        assert(!hakios_gpu_submit(&at,&word,1) && !hakios_gpu_recover());
    }

    // Without its part of the system cache the GPU works as before.
    for (flaw=KEEP_STUCK;flaw<=KEEP_TAKEN;flaw++) {
        fresh();
        coral_gpu_init();
        assert(hakios_gpu_ready() && !core.kept && !core.walks_kept && !space.attribute && !hw.gpu[GBIF_SLICE]);
        hakios_gpu_stop();
    }
    lost=0;
    flaw=OK;
    fresh();
    coral_gpu_init();
    assert(hakios_gpu_ready() && metal && started && worker && look().named && look().step==CORAL_STEP_READY);
    assert(core.kept && core.walks_kept && space.attribute==CORAL_PTE_KEPT && (hw.gpu[GBIF_SLICE]&0x1ffffff)==0xc6318c);
    assert(contiguous==1 && !mapped && !space.live && hw.secured[0]==1 && core.fence==3 && painted);
    uint64_t v;
    assert(hakios_gpu_parameter(3,&v) && v==(CORAL_GPU_CHIPID|1ull<<32) && hakios_gpu_parameter(1,&v) && v==640);
    assert(!hakios_gpu_parameter(0x99,&v));
    // It rings for a finished fence, once, and the line is down when the handler is done.
    assert(line && !line_masked && (hw.gpu[RBBM_MASK]&RBBM_DONE));
    {
        uint32_t word=1,fence;
        uint64_t at=CORAL_GPU_VA;
        hw.gpu[RBBM_INT]=0;
        fence=hakios_gpu_submit(&at,&word,1);
        unsigned w=wakes,c=cleared;
        if (fence) {
            assert(coral_gpu_rest(fence+5) && cleared==c);          // Nobody rang: two milliseconds
            hw.gpu[RBBM_INT]|=RBBM_DONE|2;
            line(NULL,332);
            assert(wakes==w+1 && hw.gpu[RBBM_INT]==2 && !line_masked);  // Only its own cause
            hw.gpu[RBBM_INT]=0;
        }
        assert(coral_gpu_rest(core.fence) && cleared==c+1);         // Done before the wait began
        // A line that stays up for nothing is shut, and whoever waits asks again.
        for (unsigned i=0;i<1000;i++) { assert(!line_masked); line(NULL,332); }
        assert(line_masked && !coral_gpu_rest(core.fence));
        rings=true;
        line_masked=false;
    }
    // The ceiling opens a level a second, and the clock only follows load.
    run(6000);
    assert(look().ceiling==585 && look().mhz==257);
    // A sensor that fails is 257 MHz at once, silence is the same soon after.
    sensor=false;
    run(100);
    assert(look().ceiling==257 && !coral_gpu_held());
    sensor=true;
    run(6000);
    heat.ceiling=5;
    governor=false;
    core.level=4;
    run(300);
    assert(core.level==1);
    governor=true;
    hottest=1100;
    run(50);
    assert(coral_gpu_held());
    hottest=700;
    run(50);
    assert(!coral_gpu_held());

    // The skin rules lower the same ceiling, and only a frame or a touch raises the floor.
    run(6000);
    assert(look().ceiling==585 && look().mhz==257);
    coral_frame_at=now_ms();
    run(100);
    assert(look().mhz==427);
    run(6000);
    assert(look().mhz==257);
    coral_touch_ms=now_ms();
    run(20);
    assert(look().mhz==427);        // Before the first frame
    coral_gpu_skin_input(true,1u<<3|1u<<4,47500,500,480);
    coral_frame_at=now_ms();
    run(50);
    assert(look().ceiling==345 && look().mhz==345);
    coral_gpu_skin_input(false,0,0,0,0);
    coral_frame_at=now_ms();
    run(50);
    assert(look().ceiling==257 && look().mhz==257);
    for (unsigned i=0;i<4;i++) { coral_gpu_skin_input(true,1,41500,600,500); run(1000); }
    assert(look().ceiling==427);
    for (unsigned i=0;i<4;i++) { coral_gpu_skin_input(true,1,41500,510,500); run(1000); }
    assert(look().ceiling==585 && look().mhz==257 && !ram_level && ram_bin==1);

    // A client's buffer, then a job that never ends. The tick notices, the
    // core comes back and the panel still says ready.
    uint64_t at=hakios_gpu_address(16384);
    assert(hakios_gpu_map(at,PAGES_AT,true) && hakios_gpu_map(at+4096,PAGES_AT+4096,false));
    hakios_gpu_mapped();
    uint32_t n=gpu_store((volatile uint32_t *)pages,at+4096,77);
    uint32_t f=hakios_gpu_submit(&at,&n,1);
    assert(f && hakios_gpu_done(f) && *(uint32_t *)pages[1]==77);
    run(20);
    assert(ram_level==core.level && ram_level);
    flaw=HANG_NOW;
    f=hakios_gpu_submit(&at,&n,1);
    assert(f && !hakios_gpu_done(f));
    run(3500);
    assert(!core.resets && !hakios_gpu_done(f));
    run(1000);
    assert(core.resets==1 && hakios_gpu_done(f) && hakios_gpu_ready() && metal);
    assert(look().step==CORAL_STEP_READY);
    struct coral_gpu_view later=look();
    later.now+=10*CORAL_GPU_STUCK_MS;
    assert(!coral_gpu_stuck(&later));
    f=hakios_gpu_submit(&at,&n,1);
    assert(f && hakios_gpu_done(f));
    assert(hakios_gpu_unmap(at,16384));
    hakios_gpu_address_free(at,16384);
    assert(!space.live);

    // Two exits of the window server within five minutes. The GPU keeps
    // running, new programs draw in software.
    coral_gpu_exit("SpringBoard");
    coral_gpu_exit("backboardd");
    assert(metal && !deaths.withdrawn && !lost);
    run(1000);
    coral_gpu_exit("backboardd");
    assert(!metal && hakios_gpu_ready() && look().withdrawn_at && look().deaths==2 && lost==1);
    char line[CORAL_GPU_LINE];
    later=look();
    assert(coral_gpu_line(line,&later) && !strcmp(line,"METAL OFF BB DIED X2"));
    coral_gpu_exit("backboardd");
    assert(deaths.count==2);

    // A recovery that fails cuts the stream, removes the name and stays down.
    fresh();
    coral_gpu_init();
    assert(metal);
    flaw=RESUME_FAILS;
    assert(!hakios_gpu_recover() && !hakios_gpu_ready() && !metal && coral_gpu_parked(&core));
    assert(hakios_gpu_unmap(CORAL_GPU_VA,4096) && !hakios_gpu_recover() && !board_gpu_tick(speed_tick));
    later=look();
    assert(coral_gpu_line(line,&later) && !strcmp(line,"METAL OFF GPU STOPPED"));
    // So does a hang too many, and a table walk that never ends.
    flaw=OK;
    fresh();
    coral_gpu_init();
    for (unsigned i=0;i<CORAL_GPU_RECOVERIES;i++) assert(hakios_gpu_recover());
    assert(!hakios_gpu_recover() && !hakios_gpu_ready() && !metal);
    fresh();
    coral_gpu_init();
    flaw=TLB_STUCK;
    assert(!hakios_gpu_unmap(CORAL_GPU_VA,4096) && !hakios_gpu_ready() && !metal);
    // The end of the run, twice, and from a panic.
    flaw=OK;
    fresh();
    coral_gpu_init();
    hakios_adreno_stop();
    hakios_adreno_stop();
    hakios_adreno_quiesce();
    assert(!hakios_gpu_ready() && hw.gmu[GMU_RESET]==1);
    fresh();
    coral_gpu_init();
    hakios_adreno_quiesce();
    assert(!hakios_gpu_ready() && coral_gpu_parked(&core));
    puts("GPU kernel file PASS");
}
