// SPDX-License-Identifier: MIT
// The whole bring-up on the model, then submissions, recovery, addresses and
// the plain rules for heat, speed, memory and withdrawal.
#include "gpu_model.h"
#include "../drivers/coral_gpu_policy.h"

static struct coral_gpu gpu(void)
{
    return (struct coral_gpu){.io=&io,.image=&image,.mem=private_ram,.meta=(uint32_t *)metadata,.zap=(uint32_t *)region,
        .physical=coral_gpu_private.start,.tables=TABLES_AT,.database=(uintptr_t)database,
        .database_bytes=sizeof(database),.database_read=database_read};
}

static bool begin(struct coral_gpu *g)
{
    power_on();
    *g=gpu();
    gpu_begin(g,CORAL_STEP_MEMORY);
    return gpu_memory(g,PRIV_META) && coral_gpu_bring_up(g,physical);
}

// Which step has to name each flaw, and how many TrustZone calls it may cost.
static const struct { int flaw; unsigned step,secured; } expected[]={
    {NO_GCC,CORAL_STEP_CLOCKS,0},{GX_ALREADY,CORAL_STEP_CLOCKS,0},{NO_RAIL,CORAL_STEP_RAILS,0},
    {BAD_FUSE,CORAL_STEP_RAILS,0},{NO_CX,CORAL_STEP_CX,0},{NO_SNOC,CORAL_STEP_CX,0},
    {NO_RCG,CORAL_STEP_GMU_CLOCK,0},{NO_CXO,CORAL_STEP_GMU_CLOCK,0},{GMU_RUNS,CORAL_STEP_GMU_CLOCK,0},
    {CLIENTPD,CORAL_STEP_SMMU,0},{PASS_THROUGH,CORAL_STEP_SMMU,0},{STREAM_TAKEN,CORAL_STEP_SMMU,0},{BANK_TAKEN,CORAL_STEP_SMMU,0},
    {PAGE64K,CORAL_STEP_SMMU,0},{TLB_STUCK,CORAL_STEP_GMU_TABLES,0},{SMR_DROPS,CORAL_STEP_GMU_TABLES,0},
    {SEQ_DROPS,CORAL_STEP_GMU_POWER,0},{TCM_DROPS,CORAL_STEP_GMU_LOAD,0},{NO_RESULT,CORAL_STEP_GMU_START,0},
    {GMU_FAULTS,CORAL_STEP_GMU_START,0},{NO_HFI,CORAL_STEP_GMU_START,0},{NO_ACK,CORAL_STEP_HFI,0},
    {NACK,CORAL_STEP_HFI,0},{NO_GX,CORAL_STEP_GX,0},{GX_HALF,CORAL_STEP_GX,0},{REGS_DROP,CORAL_STEP_GPU_SETUP,0},
    {NO_INIT,CORAL_STEP_SQE,0},{CP_FAULTS,CORAL_STEP_SQE,0},{ZAP_INIT,CORAL_STEP_ZAP_INIT,1},
    {ZAP_MEM,CORAL_STEP_ZAP_MEMORY,2},{ZAP_AUTH,CORAL_STEP_ZAP_START,3},{ZAP_ANSWER,CORAL_STEP_ZAP_START,3},
    {NO_FENCE,CORAL_STEP_FENCE,3},{WRONG_WORD,CORAL_STEP_FENCE,3},{LAST_PAGE,CORAL_STEP_FENCE,3},
};

static void no_clean(const volatile void *p,uint64_t n) { assert(p && n); }

static void failures(void)
{
    struct coral_gpu g;
    for (unsigned i=0;i<sizeof(expected)/sizeof(*expected);i++) {
        flaw=expected[i].flaw;
        assert(!begin(&g));
        if (g.failed!=expected[i].step) {
            fprintf(stderr,"flaw %d stopped at %s, detail %#x\n",flaw,coral_gpu_step_name(g.failed),g.detail);
            abort();
        }
        assert(hw.last==expected[i].step);          // Nothing ran after the failure
        unsigned secured=hw.secured[0]+hw.secured[1]+hw.secured[2];
        assert(secured==expected[i].secured && !hw.resumed);
        if (secured && !gpu_zap(&g)) assert(hw.secured[0]==1);      // Never a second try
        bool started=g.gmu;
        coral_gpu_park(&g);
        coral_gpu_park(&g);
        if (started) assert(hw.gmu[GMU_RESET]==1);
        if (cx() && expected[i].step>CORAL_STEP_GMU_TABLES) {
            assert(coral_gpu_parked(&g));
            for (unsigned s=0;s<3;s++) assert(!(hw.smmu[0x800/4+s]>>31));
        }
        assert(!hw.running);
    }
    // A stuck CPU cell in either block.
    flaw=OK;
    power_on();
    g=gpu();
    gpu_begin(&g,CORAL_STEP_MEMORY);
    assert(gpu_memory(&g,PRIV_META));
    for (unsigned i=0;i<PRIV_META;i++) assert(!private_ram[i]);
}

static void success(void)
{
    struct coral_gpu g;
    struct coral_gpu_space s;
    flaw=BAD_AHB;                                   // Merely off at first. It turns on.
    assert(begin(&g));
    flaw=OK;
    assert(begin(&g));
    assert(!g.failed && g.level==1 && !hw.secure && hw.buffers==1 && g.ran==1 && g.fence==1);
    for (unsigned i=CORAL_STEP_MEMORY;i<=CORAL_STEP_FENCE;i++) assert(hw.steps[i]==1);
    assert(gpu_words(&g,PRIV_LAST+4092)[0]==0xc0a10003 && gpu_words(&g,PRIV_FIRST)[0]==0xc0a10000);
    // The same tables serve the clients.
    coral_space_init(&s,(uint64_t *)tables,TABLES_AT,no_clean);
    uint64_t a=coral_space_take(&s,8192),b=coral_space_take(&s,1);
    assert(a==CORAL_GPU_VA && b==a+0x20000);
    assert(coral_space_map(&s,a,PAGES_AT,false) && coral_space_map(&s,a+4096,PAGES_AT+4096,true));
    assert(coral_space_map(&s,b,PAGES_AT+3*4096,false));
    coral_space_commit(&s);
    memset(pages,0,sizeof(pages));
    volatile uint32_t *ib=(volatile uint32_t *)pages[1];
    unsigned n=gpu_store(ib,b+16,0x1234);
    n+=gpu_store(ib+n,a+4,0x5678);
    uint64_t at=a+4096;
    uint32_t f=gpu_submit(&g,&at,&n,1);
    assert(f==2 && gpu_finish(&g,f,1000) && *(uint32_t *)(pages[3]+16)==0x1234 && *(uint32_t *)(pages[0]+4)==0x5678);
    assert(!gpu_faults(&g,GPU_BANK));
    // A write to a read-only page and one past the end only fault.
    n=gpu_store(ib,a+4096,9);
    n+=gpu_store(ib+n,a+8192,9);
    f=gpu_submit(&g,&at,&n,1);
    assert(gpu_finish(&g,f,1000) && gpu_faults(&g,GPU_BANK)==2 && ib[0]==gpu_packet(OP_WRITE,3));
    hw.smmu[(0x9000+BANK_FSR)/4]=0;
    // Around the ring many times, up to the largest submission.
    static uint64_t many[128];
    static uint32_t words[128];
    n=gpu_store(ib,b+20,1);
    for (unsigned i=0;i<128;i++) { many[i]=at; words[i]=n; }
    for (unsigned i=0;i<200;i++) {
        unsigned count=1+(i*37)%128;
        f=gpu_submit(&g,many,words,count);
        assert(f && gpu_finish(&g,f,1000));
        gpu_times(&g);
    }
    for (unsigned i=0;i<100;i++) assert(gpu_finish(&g,gpu_submit(&g,&at,&n,1),1000));
    gpu_times(&g);
    assert(g.ran==203+TIMES && g.timed==g.fence);
    assert(!gpu_faults(&g,GPU_BANK) && !gpu_submit(&g,many,words,0));
    // Every level, more requests than the 12-bit sequence holds.
    for (unsigned i=0;i<9000;i++) assert(!gpu_set_level(&g,1+i%5) && hw.level==1+i%5);
    assert(gpu_set_level(&g,0) && gpu_set_level(&g,6));

    // The core stops reading. The ring fills, then a reset gives it back.
    flaw=HANG_NOW;
    unsigned taken=0;
    while ((f=gpu_submit(&g,&at,&n,1))) ++taken;
    assert(taken>200 && taken<350 && !gpu_finish(&g,g.fence,1000) && gpu_ring_free(&g)<30);
    uint32_t last=g.fence;
    assert(coral_gpu_recover(&g) && g.resets==1 && hw.resumed==1 && hw.secured[0]==1 && gpu_passed(&g,last));
    f=gpu_submit(&g,&at,&n,1);
    assert(f==last+1 && gpu_finish(&g,f,1000));
    flaw=RESUME_FAILS;
    assert(!coral_gpu_recover(&g));
    flaw=HALT_STUCK;
    assert(!coral_gpu_recover(&g));
    hw.cc[0x100c/4]=0;
    assert(!coral_gpu_recover(&g) && !gpu_submit(&g,&at,&n,1));
    flaw=OK;
    // GX went away. Parking must not touch a GPU register now.
    hw.gx=false;
    coral_gpu_park(&g);
    assert(coral_gpu_parked(&g) && hw.gmu[GMU_RESET]==1);
    // The number of a submission skips zero, which means none.
    assert(begin(&g));
    g.fence=UINT32_MAX;
    gpu_words(&g,PRIV_SCRATCH)[FENCE_AT/4]=UINT32_MAX;
    g.timed=UINT32_MAX;
    n=gpu_store((volatile uint32_t *)pages[1],GPU_VA_TEST+64,1);
    assert(coral_space_map(&s,at,PAGES_AT+4096,true));
    assert(gpu_submit(&g,&at,&n,1)==1 && gpu_finish(&g,1,1000));
    gpu_times(&g);
}

static void addresses(void)
{
    static struct coral_gpu_space s;
    static uint64_t shadow[CORAL_GPU_VA_BYTES/CORAL_GPU_GRANULE/64],held[4096],size[4096];
    unsigned seed=1,live=0;
    coral_space_init(&s,(uint64_t *)tables,TABLES_AT,no_clean);
    assert(!coral_space_take(&s,0) && !coral_space_take(&s,CORAL_GPU_VA_BYTES) && !coral_space_take(&s,UINT64_MAX));
    assert(s.refused==3);
    for (unsigned i=0;i<200000;i++) {
        seed=seed*1103515245+12345;
        unsigned r=seed>>8;
        if (live<4096 && (r&1 || !live)) {
            uint64_t bytes=1+(uint64_t)(r>>1)%(4u<<20),at=coral_space_take(&s,bytes);
            if (!at) continue;
            uint64_t span=coral_space_span(bytes)/CORAL_GPU_GRANULE,first=(at-CORAL_GPU_VA)/CORAL_GPU_GRANULE;
            assert(at>=CORAL_GPU_VA && at+bytes<=CORAL_GPU_VA+CORAL_GPU_VA_BYTES-CORAL_GPU_GRANULE);
            for (uint64_t j=first;j<first+span;j++) {
                assert(!(shadow[j/64]>>(j%64)&1));          // Never two owners
                shadow[j/64]|=UINT64_C(1)<<(j%64);
            }
            held[live]=at;
            size[live++]=bytes;
        } else {
            unsigned k=(r>>1)%live;
            uint64_t span=coral_space_span(size[k])/CORAL_GPU_GRANULE,first=(held[k]-CORAL_GPU_VA)/CORAL_GPU_GRANULE;
            for (uint64_t j=first;j<first+span;j++) shadow[j/64]&=~(UINT64_C(1)<<(j%64));
            assert(coral_space_give(&s,held[k],size[k]));
            assert(!coral_space_give(&s,held[k],size[k]));      // Twice changes nothing
            --live;
            held[k]=held[live];
            size[k]=size[live];
        }
        assert(s.live==live);
    }
    while (live) { --live; assert(coral_space_give(&s,held[live],size[live])); }
    assert(!s.used && s.holes==1 && coral_space_largest(&s)==CORAL_GPU_VA_BYTES && !s.lost);
    assert(!coral_space_give(&s,CORAL_GPU_VA,1) && !coral_space_give(&s,0,4096));
    // Entries outside the range, unaligned, or above the SMMU's 36 bits.
    assert(!coral_space_map(&s,CORAL_GPU_VA-4096,PAGES_AT,false) && !coral_space_map(&s,CORAL_GPU_VA+CORAL_GPU_VA_BYTES,PAGES_AT,false));
    assert(!coral_space_map(&s,CORAL_GPU_VA+1,PAGES_AT,false) && !coral_space_map(&s,CORAL_GPU_VA,CORAL_GPU_PA_LIMIT,false));
    assert(!coral_space_map(&s,CORAL_GPU_VA,0,false));
    assert(coral_space_map(&s,CORAL_GPU_VA+CORAL_GPU_VA_BYTES-4096,PAGES_AT,false));
    assert(s.dirty_high==CORAL_GPU_TABLES*512ull && ((uint64_t *)tables)[CORAL_GPU_TABLES*512-1]==(PAGES_AT|0x643));
}

static void skin(void)
{
    // SKIN-MONITOR: 427, 345 and 257 MHz. The three CPU 7 bits do nothing here.
    assert(coral_gpu_skin_level(true,7,5)==5 && coral_gpu_skin_level(true,15,5)==3);
    assert(coral_gpu_skin_level(true,31,5)==2 && coral_gpu_skin_level(true,63,5)==1 && coral_gpu_skin_level(false,0,5)==1);
    struct coral_gpu_split s={0};
    assert(coral_gpu_split_sample(&s,5,40999,900,500)==5);      // Cool skin, the difference is no matter
    assert(coral_gpu_split_sample(&s,5,41000,579,500)==5);
    for (unsigned i=0;i<9;i++) (void)coral_gpu_split_sample(&s,5,41000,580,500);
    assert(s.level==3);                                         // Never below 427 MHz
    assert(coral_gpu_split_sample(&s,5,40000,530,500)==3 && s.armed);
    assert(coral_gpu_split_sample(&s,5,40000,520,500)==4);
    (void)coral_gpu_split_sample(&s,5,41000,600,500);
    assert(coral_gpu_split_sample(&s,5,39000,900,500)==4 && !s.armed && coral_gpu_split_sample(&s,5,39000,900,500)==5);
}

static void heat(void)
{
    struct coral_gpu_heat h={0};
    coral_gpu_heat_sample(&h,5,false,0);
    assert(h.hold && h.ceiling==1);                 // Nothing before a first reading
    coral_gpu_heat_sample(&h,5,true,400);
    assert(!h.hold && h.ceiling==1);
    for (unsigned i=0;i<4*CORAL_GPU_RISE;i++) coral_gpu_heat_sample(&h,5,true,CORAL_GPU_COOL);
    assert(h.ceiling==5);
    for (unsigned i=0;i<1000;i++) coral_gpu_heat_sample(&h,5,true,CORAL_GPU_COOL+1);
    assert(h.ceiling==5);
    for (unsigned want=4;want;want--) {             // One down for each sample at 85 C
        coral_gpu_heat_sample(&h,5,true,CORAL_GPU_WARM);
        assert(h.ceiling==want);
    }
    coral_gpu_heat_sample(&h,5,true,CORAL_GPU_WARM);
    assert(h.ceiling==1 && !h.hold);
    // A warm sample starts the count for the way up again.
    for (unsigned i=0;i<10*CORAL_GPU_RISE;i++) coral_gpu_heat_sample(&h,5,true,i%50 ? 700 : 810);
    assert(h.ceiling==1);
    for (unsigned i=0;i<2*CORAL_GPU_RISE;i++) coral_gpu_heat_sample(&h,5,true,700);
    assert(h.ceiling==3);
    coral_gpu_heat_sample(&h,5,false,700);
    assert(h.ceiling==1 && !h.hold);                // A missing sensor: 257 MHz at once
    coral_gpu_heat_sample(&h,5,true,CORAL_GPU_HOLD);
    assert(h.hold);
    coral_gpu_heat_sample(&h,5,false,0);
    coral_gpu_heat_sample(&h,5,true,CORAL_GPU_RESUME+1);
    assert(h.hold);
    coral_gpu_heat_sample(&h,5,true,CORAL_GPU_RESUME);
    assert(!h.hold && CORAL_GPU_HOLD<1250);

    static const uint32_t khz[]={0,257000,345000,427000,499200,585000};
    struct coral_gpu_load l={0};
    assert(coral_gpu_pick(&l,khz,1,5,100)==2 && coral_gpu_pick(&l,khz,1,1,100)==1);
    assert(coral_gpu_pick(&l,khz,5,2,100)==2 && coral_gpu_pick(&l,khz,5,0,0)==1);
    assert(coral_gpu_pick(&l,khz,5,5,100)==5 && coral_gpu_pick(&l,khz,3,5,80)==4);
    for (unsigned from=5;from>1;from--) {
        for (unsigned i=1;i<CORAL_GPU_PATIENCE;i++) assert(coral_gpu_pick(&l,khz,from,5,0)==from);
        assert(coral_gpu_pick(&l,khz,from,5,0)==from-1);
    }
    for (unsigned level=1;level<6;level++) for (unsigned top=0;top<6;top++) for (unsigned busy=0;busy<140;busy++) {
        unsigned v=coral_gpu_pick(&l,khz,level,top,busy);
        assert(v>=1 && v<=(top ? top : 1));         // Never above the ceiling
    }
}

static void limits(void)
{
    const uint64_t m=CORAL_GPU_MIB;
    assert(coral_gpu_admit(m,0,0,false) && !coral_gpu_admit(0,0,0,true) && !coral_gpu_admit(257*m,0,0,true));
    assert(coral_gpu_admit(m,383*m,383*m,false) && !coral_gpu_admit(m,384*m,384*m,false));
    assert(coral_gpu_admit(m,384*m,384*m,true));
    assert(coral_gpu_class(0)==0 && coral_gpu_class(61440)==61440 && coral_gpu_class(65536)==65536);
    unsigned classes=0;
    for (uint64_t n=65536,last=0;n<=8*m;n+=4096) {
        uint64_t c=coral_gpu_class(n);
        assert(c>=n && c-n<=n/8 && !(c%4096) && coral_gpu_class(c)==c && c>=last);
        classes+=c!=last;
        last=c;
    }
    assert(classes==57 && coral_gpu_class(256*m)==256*m && coral_gpu_class(256*m+1)==256*m+1);
    assert(coral_gpu_admit(m,0,767*m,false) && !coral_gpu_admit(m,0,768*m,false));
    assert(coral_gpu_admit(256*m,0,768*m,true) && !coral_gpu_admit(256*m+1,0,768*m,true) && !coral_gpu_admit(1,0,1024*m,true));
    assert(!coral_gpu_admit(1,0,UINT64_MAX,true) && !coral_gpu_admit(UINT64_MAX,0,0,true));
    assert(!coral_gpu_admit(1,UINT64_MAX,0,false));
}

static void deaths(void)
{
    struct coral_gpu_deaths d={0};
    assert(!coral_gpu_death(&d,0) && coral_gpu_death(&d,300) && d.withdrawn && !coral_gpu_death(&d,301));
    d=(struct coral_gpu_deaths){0};
    assert(!coral_gpu_death(&d,100) && !coral_gpu_death(&d,401) && !d.withdrawn);
    assert(!coral_gpu_death(&d,1000) && coral_gpu_death(&d,1300) && d.count==4);

    struct coral_gpu_view v={0};
    char line[CORAL_GPU_LINE];
    (void)coral_gpu_line(line,&v);
    assert(!line[0]);
    for (unsigned i=1;i<CORAL_STEP_COUNT;i++) for (unsigned failed=0;failed<2;failed++) {
        v=(struct coral_gpu_view){.step=i,.failed=failed ? i : 0,.detail=UINT32_MAX,.mhz=585,.ceiling=585,.resets=8,.held=true};
        coral_gpu_line(line,&v);
        assert(line[0] && strlen(line)<=25);
        coral_gpu_detail(line,&v);
        assert(strlen(line)<=25);
        v.now=CORAL_GPU_STUCK_MS;
        assert(coral_gpu_stuck(&v)==(!failed && i<CORAL_STEP_READY));
    }
    v=(struct coral_gpu_view){.step=CORAL_STEP_READY,.withdrawn_at=1,.ready=true,.deaths=2};
    assert(coral_gpu_line(line,&v) && !strcmp(line,"METAL OFF BB DIED X2"));
    v=(struct coral_gpu_view){.step=CORAL_STEP_READY,.named=true,.mhz=257,.ceiling=499};
    assert(!coral_gpu_line(line,&v) && !strcmp(line,"METAL 257/499 R0"));
}

int main(void)
{
    success();
    failures();
    addresses();
    heat();
    skin();
    limits();
    deaths();
    puts("GPU core PASS");
}
