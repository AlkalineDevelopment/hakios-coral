// SPDX-License-Identifier: MIT
// The whole bring-up against a small model of the blocks behind it. The model
// aborts on any access that real silicon would never answer, walks the same
// page tables as the SMMU and executes the ring. Every step can be broken.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../drivers/coral_gpu_core.h"
#include "../drivers/coral_gpu_policy.h"

enum { OK, BAD_AHB, NO_GCC, GX_ALREADY, NO_RAIL, BAD_FUSE, NO_CX, NO_SNOC, NO_RCG, NO_CXO, GMU_RUNS,
       CLIENTPD, STREAM_TAKEN, BANK_TAKEN, PAGE64K, TLB_STUCK, SMR_DROPS, SEQ_DROPS, TCM_DROPS, NO_RESULT,
       GMU_FAULTS, NO_HFI, NO_ACK, NACK, NO_GX, GX_HALF, REGS_DROP, NO_INIT, CP_FAULTS, ZAP_INIT, ZAP_MEM,
       ZAP_AUTH, ZAP_ANSWER, STAYS_SECURE, NO_FENCE, WRONG_WORD, LAST_PAGE, HANG_NOW, HALT_STUCK, RESUME_FAILS, FLAWS };
static int flaw;

// ---- memory --------------------------------------------------------------
enum { PAGES=64 };
static _Alignas(8) uint8_t private_ram[PRIV_META],metadata[PRIV_META_BYTES],region[CORAL_GPU_ZAP_BYTES];
static _Alignas(8) uint8_t tables[4096*CORAL_GPU_TABLES],pages[PAGES][4096];
#define TABLES_AT UINT64_C(0x180000000)
#define PAGES_AT  UINT64_C(0x1c0000000)

static uint8_t *ram(uint64_t pa)
{
    if (pa>=coral_gpu_private.start && pa-coral_gpu_private.start<PRIV_META)
        return private_ram+(pa-coral_gpu_private.start);
    if (pa>=TABLES_AT && pa-TABLES_AT<sizeof(tables)) return tables+(pa-TABLES_AT);
    if (pa>=PAGES_AT && pa-PAGES_AT<sizeof(pages)) return (uint8_t *)pages+(pa-PAGES_AT);
    fprintf(stderr,"stray physical address %#llx\n",(unsigned long long)pa);
    abort();
}

// ---- registers -----------------------------------------------------------
static struct {
    uint32_t gcc[4],cc[0x1600/4],gmu[0x9800],rsc[0x800/4],pdc[0x6000/4],seq[8],gpu[0x40000/4],smmu[0x10000/4];
    uint32_t itcm[4096],dtcm[4096];
    bool gx,running,secure,zapped,zap_ready,fresh,halted;
    unsigned steps[CORAL_STEP_COUNT],last,secured[4],resumed,polls,messages,level,buffers,parked;
    uint64_t clock;
    uint32_t at;
} hw;

static bool cx(void) { return coral_gpu_powered(hw.cc[0x106c/4]); }
static bool runs(uint32_t v) { return coral_gpu_runs(v); }

static uint64_t walk(unsigned bank,uint64_t va,bool write,bool user,bool *ok)
{
    uint32_t *b=&hw.smmu[(0x8000+0x1000*bank)/4];
    *ok=false;
    if (!(b[0]&1)) return 0;
    uint64_t at=(uint64_t)b[BANK_TTBR0/4+1]<<32|b[BANK_TTBR0/4],entry=0;
    unsigned size=b[BANK_TCR/4]&63;
    if (va>>(64-size)) goto fault;
    for (unsigned level=1;level<4;level++) {
        entry=((uint64_t *)ram(at))[(va>>(39-9*level))&511];
        if ((entry&3)!=3) goto fault;
        at=entry&UINT64_C(0xffffff000);
    }
    assert((entry&0x71c)==(CORAL_PTE_SHARED|CORAL_PTE_USED));   // Attribute 0, shared, accessed
    if ((user && !(entry&CORAL_PTE_USER)) || (write && (entry&CORAL_PTE_READONLY))) goto fault;
    *ok=true;
    return at|(va&4095);
fault:
    b[BANK_FSR/4]|=2;
    b[BANK_FAR/4]=(uint32_t)va;
    return 0;
}
static uint32_t fetch(unsigned bank,uint64_t va,bool user,bool *ok)
{
    uint64_t pa=walk(bank,va,false,user,ok);
    return *ok ? *(uint32_t *)ram(pa) : 0;
}
static bool store(unsigned bank,uint64_t va,uint32_t v,bool user)
{
    bool ok;
    uint64_t pa=walk(bank,va,true,user,&ok);
    if (ok) *(uint32_t *)ram(pa)=v;
    return ok;
}

// One matching stream per initiator, as the hardware wants it.
static unsigned stream_bank(uint32_t id)
{
    unsigned found=0,bank=99;
    for (unsigned i=0;i<6;i++) {
        uint32_t m=hw.smmu[0x800/4+i];
        if (m>>31 && !((m^id)&0x7fff&~(m>>16))) { ++found; bank=hw.smmu[0xc00/4+i]&255; }
    }
    assert(found<=1);
    return bank;
}

static void gmu_message(void)
{
    bool ok;
    uint32_t base=hw.gmu[GMU_QUEUE_AT],q[64],msg[256];
    assert(stream_bank(5)==GMU_BANK && base==GMU_VA_HFI && hw.gmu[GMU_QUEUES]==1);
    for (unsigned i=0;i<42;i++) { q[i]=fetch(GMU_BANK,base+4*i,true,&ok); assert(ok); }
    assert(q[1]==168 && q[4]==3 && q[6]==1 && q[18]==1 && q[8]==(10u<<8) && q[20]==((10u<<8)|1));
    uint32_t r=q[16],w=q[17];
    while (r!=w) {
        uint32_t head=fetch(GMU_BANK,q[7]+4*r,true,&ok),n=(head>>8)&255,id=head&255;
        assert(ok && n && n<=200);
        for (unsigned i=0;i<n;i++) msg[i]=fetch(GMU_BANK,q[7]+4*((r+i)&1023),true,&ok);
        r=(r+n+3)&1020;
        uint32_t code=0;
        static const uint8_t order[]={4,3,14,10,30};
        if (hw.messages<5) assert(id==order[hw.messages]);
        else assert(id==30);
        if (id==4) {
            assert(n==59 && msg[1]==6 && msg[2]==2 && msg[5]==0 && msg[8]==257000 && msg[20]==585000 && msg[54]==200000);
            assert((msg[6]>>16)>=64 && (msg[18]>>16)>=256 && (msg[53]>>16)>=48 && msg[7]==UINT32_MAX);
        } else if (id==3) assert(n==160 && msg[1]==1 && msg[24]==0x50000 && msg[34]==0x40000000);
        else if (id==14) assert(n==2);
        else if (id==10) assert(n==1);
        else {
            assert(n==4 && msg[1]==1 && msg[2]>=1 && msg[2]<=5 && msg[3]==0);
            hw.level=msg[2];
        }
        if (flaw==NACK && id==3) code=7;
        ++hw.messages;
        assert(store(GMU_BANK,base+4*16,r,true));
        if (flaw==NO_ACK && id==14) return;
        // An error report without a sequence first, then the answer.
        uint32_t back=fetch(GMU_BANK,base+4*29,true,&ok),reply[8]={1<<16|4<<8|100,0,1,2,1u<<16|4u<<8|id,head,code,0};
        for (unsigned i=id==30 ? 0 : 4;i<8;i++,back=(back+1)&1023) assert(store(GMU_BANK,q[19]+4*back,reply[i],true));
        assert(store(GMU_BANK,base+4*29,back,true));
        hw.gmu[GMU_INFO]|=1;
    }
}

static void execute(uint32_t *get,uint32_t end,uint64_t base,uint32_t wrap,bool user)
{
    bool ok;
#define NEXT() ({ uint32_t v_=fetch(GPU_BANK,base+4*((*get)++%wrap),user,&ok); if (!ok) return; v_; })
    while (*get%wrap!=end%wrap || (user && *get!=end)) {
        uint32_t head=NEXT();
        if (head>>28==4) {
            assert((head&127)==1 && !user);
            uint32_t reg=(head>>8)&0x3ffff;
            hw.gpu[reg]=NEXT();
            continue;
        }
        assert(head>>28==7);
        uint32_t op=(head>>16)&127,n=head&0x3fff,p[8]={0};
        assert(__builtin_parity(n)!=(int)((head>>15)&1) && __builtin_parity(op)!=(int)((head>>23)&1) && n<=8);
        for (unsigned i=0;i<n;i++) p[i]=NEXT();
        uint64_t to=(uint64_t)p[1]<<32|p[0];
        if (op==OP_INIT) { assert(n==8 && p[0]==0x2f && !user && hw.fresh); hw.fresh=false; }
        else assert(!hw.fresh);
        if (op==OP_SECURE) { assert(!p[0] && hw.zap_ready); if (flaw!=STAYS_SECURE) hw.secure=false; }
        else if (op==OP_BUFFER) {
            assert(!user && !hw.secure);
            uint32_t at=0;
            ++hw.buffers;
            execute(&at,p[2],to,UINT32_MAX,true);
        } else if (op==OP_WRITE) {
            assert(user);
            if (flaw==WRONG_WORD) p[2]^=1;
            if (flaw==LAST_PAGE && to>=GPU_VA_LAST && to<GPU_VA_LAST+4096) continue;
            store(GPU_BANK,to,p[2],user);
        } else if (op==OP_REG_TO_MEM) {
            assert(n==3 && p[0]==(CP_CLOCK|2u<<18|1u<<30));
            uint64_t va=(uint64_t)p[2]<<32|p[1];
            hw.clock+=5000;
            store(GPU_BANK,va,(uint32_t)hw.clock,false);
            store(GPU_BANK,va+4,(uint32_t)(hw.clock>>32),false);
        } else if (op==OP_EVENT && n==4) {
            assert(p[0]==EVENT_FLUSH);
            if (flaw!=NO_FENCE) store(GPU_BANK,(uint64_t)p[2]<<32|p[1],p[3],false);
        } else assert(op==OP_IDLE || op==OP_INIT || op==OP_SECURE || op==OP_BUFFER || (op==OP_EVENT && n==1));
    }
#undef NEXT
}

static uint32_t *reg_at(uint32_t a,bool write)
{
    assert(!(a&3));
    if (a>=GCC_REG(0x71000) && a<GCC_REG(0x71158)) {
        unsigned i=a==GCC_REG(0x71004) ? 0 : a==GCC_REG(0x7100c) ? 1 : a==GCC_REG(0x71018) ? 2 : 3;
        assert(i<3 || a==GCC_REG(0x71154));
        return &hw.gcc[i];
    }
    if (a==CORAL_GPU_FUSE) { static uint32_t fuse; assert(!write); fuse=flaw==BAD_FUSE ? 0xe0000000 : 0x20000000; return &fuse; }
    assert(runs(hw.gcc[0]));
    if (a>=CORAL_GPU_CC && a<CORAL_GPU_CC+sizeof(hw.cc)) return &hw.cc[(a-CORAL_GPU_CC)/4];
    if (a>=PDC_REG(0) && a<PDC_REG(0)+sizeof(hw.pdc)) return &hw.pdc[(a-PDC_REG(0))/4];
    if (a>=PDC_SEQ(0) && a<PDC_SEQ(8)) return &hw.seq[(a-PDC_SEQ(0))/4];
    assert(cx() && runs(hw.gcc[2]) && runs(hw.cc[0x1078/4]) && runs(hw.cc[0x109c/4]) && runs(hw.cc[0x1098/4]));
    if (a>=CORAL_GPU_SMMU && a<CORAL_GPU_SMMU+sizeof(hw.smmu)) return &hw.smmu[(a-CORAL_GPU_SMMU)/4];
    if (a>=RSC_REG(0) && a<RSC_REG(0)+sizeof(hw.rsc)) return &hw.rsc[(a-RSC_REG(0))/4];
    if (a>=GMU_REG(GMU_ITCM) && a<GMU_REG(GMU_ITCM+4096)) return &hw.itcm[(a-GMU_REG(GMU_ITCM))/4];
    if (a>=GMU_REG(GMU_DTCM) && a<GMU_REG(GMU_DTCM+4096)) return &hw.dtcm[(a-GMU_REG(GMU_DTCM))/4];
    if (a>=GMU_REG(0) && a<GMU_REG(0)+sizeof(hw.gmu)) return &hw.gmu[(a-GMU_REG(0))/4];
    assert(a>=GPU_REG(0) && a<GPU_REG(0)+sizeof(hw.gpu));
    unsigned n=(a-GPU_REG(0))/4;
    assert(hw.gx || (n>=0x3c03 && n<=0x3c06));      // The bus side is on CX
    return &hw.gpu[n];
}

static uint32_t model_read(uint32_t a)
{
    ++hw.polls;
    uint32_t *p=reg_at(a,false);
    if (flaw==HANG_NOW && a==GPU_REG(CP_READ)) return hw.gpu[CP_READ];
    return *p;
}

static void model_write(uint32_t a,uint32_t v)
{
    uint32_t *p=reg_at(a,true);
    unsigned gmu=(a-GMU_REG(0))/4;
    bool inside=a>=GMU_REG(0) && a<RSC_REG(0)+sizeof(hw.rsc);
    if (p>=hw.gcc && p<hw.gcc+4) {
        unsigned i=(unsigned)(p-hw.gcc);
        bool stuck=(i==0 && flaw==NO_GCC) || (i==2 && (flaw==NO_SNOC || !cx())) || i==1;
        *p=v&1 ? (stuck ? 0x80000001 : 1) : 0x80000000;     // The NoC branch never reports
        return;
    }
    if (a==CC_REG(0x106c)) { *p=v&1 ? v|1 : flaw==NO_CX ? v&0x7fffffff : v|0x80000000; return; }
    if (a==CC_REG(0x1120)) { assert((hw.cc[0x1124/4]&0x71f)==1); *p=flaw==NO_RCG ? v : v&~1u; return; }
    if (a==CC_REG(0x1078) || a==CC_REG(0x109c) || a==CC_REG(0x1098)) {
        assert(cx());
        *p=flaw==NO_CXO && a==CC_REG(0x109c) ? 0x80000001 : 1;
        return;
    }
    if (a>=CORAL_GPU_SMMU && a<CORAL_GPU_SMMU+sizeof(hw.smmu)) {
        uint32_t off=a-CORAL_GPU_SMMU;
        if (flaw==SMR_DROPS && off>=0x800 && off<0x818) return;
        if (off==0x800+4*GPU_STREAM && !v) hw.parked++;
        if (off>=0x8000 && (off&0xfff)==BANK_FSR) { *p&=~v; return; }
        *p=v;
        if (off>=0x8000 && (off&0xfff)==BANK_SYNC) hw.smmu[(off-BANK_SYNC+BANK_BUSY)/4]=flaw==TLB_STUCK;
        return;
    }
    if (a==RSC_REG(0x180) && flaw==SEQ_DROPS) return;
    if (p>=hw.itcm && p<hw.itcm+4096 && flaw==TCM_DROPS) return;
    if (inside && gmu==GMU_ACK) { hw.gmu[GMU_INFO]&=~v; return; }
    *p=v;
    if (inside && gmu==GMU_RESET && !v) {
        bool ok;
        // The core fetches from both cache windows before anything else.
        assert(stream_bank(5)==GMU_BANK && stream_bank(0x405)==GMU_BANK && stream_bank(4)==GMU_BANK);
        assert(fetch(GMU_BANK,GMU_VA_ICACHE,false,&ok)==0x1c001c00 && ok);
        assert(fetch(GMU_BANK,GMU_VA_DCACHE+0x13000,false,&ok)==0xdc00dc00 && ok);
        assert(hw.itcm[0]==0x17c017c0 && hw.dtcm[0xff8]==0x20000105 && hw.pdc[0x1140]==0x80000001);
        if (flaw==GMU_FAULTS) (void)fetch(GMU_BANK,0x70000000,false,&ok);
        if (flaw!=NO_RESULT && flaw!=GMU_FAULTS) hw.gmu[GMU_RESULT]=0xbabeface;
        if (flaw!=NO_HFI) hw.gmu[GMU_HFI_STATUS]=1;
    }
    if (inside && gmu==GMU_RING && v&1) { assert(!hw.gmu[GMU_RESET]); gmu_message(); }
    if (inside && gmu==GMU_RING && v>>30&1) {
        assert(hw.level==1);                        // 257 MHz before the core has power
        if (flaw==NO_GX) return;
        hw.gx=true;
        hw.cc[0x100c/4]=0x80000000;
        hw.gmu[GMU_SWITCH]=flaw==GX_HALF ? 0x80 : 0;
        hw.gmu[GMU_INFO]|=1u<<31;
        hw.secure=true;
    }
    if (a==GPU_REG(CP_SQE_AT) && flaw==REGS_DROP) *p=0;
    if (a==GPU_REG(RBBM_CORE_HALT)) hw.gpu[RBBM_CORE_HALTED]=flaw==HALT_STUCK ? 0 : v;
    if (a==GPU_REG(GBIF_HALT)) hw.gpu[GBIF_HALTED]=v ? hw.gpu[GBIF_HALTED]|v : 0;
    if (a==GPU_REG(RBBM_RESET) && v) {
        assert(hw.gpu[RBBM_CORE_HALTED]);
        hw.running=false;
        hw.secure=true;
        hw.zap_ready=false;
        hw.gpu[CP_READ]=hw.gpu[CP_WRITE]=0;
        hw.gpu[CP_INT]=0x80;                        // Left over, as Relish saw it
        if (flaw==HANG_NOW) flaw=OK;
    }
    if (a==GPU_REG(CP_SQE)) {
        bool ok;
        if (v==1) {
            assert(hw.gpu[CP_RING_CFG]==0x800020c && stream_bank(0)==GPU_BANK && stream_bank(0x401)==GPU_BANK);
            assert(fetch(GPU_BANK,hw.gpu[CP_SQE_AT],true,&ok)==0x5e5e0001 && ok);
            assert(!store(GPU_BANK,hw.gpu[CP_SQE_AT],0,true));      // Microcode is read only
            hw.smmu[(0x9000+BANK_FSR)/4]=0;
            hw.running=hw.fresh=true;
        } else hw.running=false;
    }
    if (a==GPU_REG(CP_WRITE) && hw.running && flaw!=HANG_NOW) {
        if (flaw==NO_INIT) return;
        if (flaw==CP_FAULTS) { hw.gpu[CP_FAULT]=4; return; }
        uint32_t at=hw.gpu[CP_READ];
        execute(&at,v,GPU_VA_RING,RING_WORDS,false);
        hw.gpu[CP_READ]=v;
    }
}

static void model_pause(unsigned us) { hw.clock+=us*19; }
static void model_step(unsigned step)
{
    assert(step>hw.last || step<CORAL_STEP_READY);
    hw.steps[step]++;
    hw.last=step;
}
static int model_secure(uint32_t call,uint32_t args,uint64_t a,uint64_t b,uint64_t c,uint64_t *answer)
{
    *answer=0;
    if (call==0x10a) {
        assert(args==2 && a==0 && b==13);
        ++hw.resumed;
        hw.zap_ready=true;
        return flaw==RESUME_FAILS ? -22 : 0;
    }
    assert(a==13 && hw.gx && hw.running);
    if (call==0x201) {
        assert(args==0x82 && b==0xbcbf0000 && !c && metadata[0]==0x7f && !hw.secured[0]++);
        if (flaw==ZAP_INIT) return -22;
    } else if (call==0x202) {
        assert(args==3 && b==0x9a915000 && c==0x2000 && hw.secured[0] && !hw.secured[1]++);
        if (flaw==ZAP_MEM) return -22;
    } else {
        assert(call==0x205 && args==1 && hw.secured[1] && !hw.secured[2]++);
        assert(!memcmp(region,"ZAPZAPZA",8) && !region[sizeof(region)-1]);
        if (flaw==ZAP_AUTH) return -22;
        if (flaw==ZAP_ANSWER) { *answer=1; return 0; }
        hw.zapped=hw.zap_ready=true;
    }
    return 0;
}
static const struct coral_gpu_io io={model_read,model_write,model_pause,model_step,model_secure};
static uint32_t physical(uintptr_t base,unsigned off) { return model_read((uint32_t)base+off); }

// ---- inputs --------------------------------------------------------------
static uint32_t gmu_file[4*5+5],database[0x400/4];
static uint32_t sqe_file[]={0xffffffff,0x5e5e0001,2,3,4,5},meta_file[]={0x464c457f,1,2,3},zap_file[]={0x5a50415a,0x415a5041};
static const struct coral_gpu_image image={
    .gmu=gmu_file,.gmu_bytes=sizeof(gmu_file),.sqe=sqe_file,.sqe_bytes=sizeof(sqe_file),
    .zap_meta=meta_file,.zap_meta_bytes=sizeof(meta_file),.zap=zap_file,.zap_bytes=sizeof(zap_file)
};
static uint32_t database_read(uintptr_t base,unsigned off) { return *(const uint32_t *)(base+off); }

static void inputs(void)
{
    static const uint32_t where[][2]={{0,0x17c017c0},{0x43fe0,0x20000105},{0x4000,0x1c001c00},{0x57000,0xdc00dc00},{0x40000,7}};
    memset(gmu_file,0,sizeof(gmu_file));
    for (unsigned i=0;i<5;i++) {
        gmu_file[5*i]=where[i][0];
        gmu_file[5*i+1]=4;
        gmu_file[5*i+4]=where[i][1];
    }
    // The three rails with the corners ios-flame read on a Pixel 4.
    static const uint16_t gfx[]={0,16,48,64,128,192,224,256,320,384,416};
    static const uint32_t name[3][3]={{0x2e786667,0x6c766c,0x30090},{0x6c2e7863,0x6c76,0x30000},{0x6c2e786d,0x6c76,0x30010}};
    memset(database,0,sizeof(database));
    database[0]=1;
    database[1]=0x0c0330db;
    database[2]=3;
    database[3]=3u<<16|72;
    for (unsigned i=0;i<3;i++) {
        uint32_t *e=database+36+6*i;
        e[0]=name[i][0]+(flaw==NO_RAIL && i==2);
        e[1]=name[i][1];
        e[4]=name[i][2];
        e[5]=(32*i)<<16|sizeof(gfx);
        memcpy((uint8_t *)database+144+72+32*i,gfx,sizeof(gfx));
    }
}

static void power_on(void)
{
    memset(&hw,0,sizeof(hw));
    memset(private_ram,0xa5,sizeof(private_ram));
    memset(tables,0,sizeof(tables));
    memset(metadata,0xa5,sizeof(metadata));
    memset(region,0xa5,sizeof(region));
    hw.gcc[0]=flaw==BAD_AHB || flaw==NO_GCC ? 0x80000000 : 1;
    hw.gcc[1]=hw.gcc[2]=hw.gcc[3]=0x80000000;
    hw.cc[0x106c/4]=1;
    hw.cc[0x100c/4]=flaw==GX_ALREADY ? 0x80000000 : 1;
    hw.cc[0x1078/4]=hw.cc[0x109c/4]=hw.cc[0x1098/4]=0x80000000;
    hw.gmu[GMU_RESET]=flaw!=GMU_RUNS;
    hw.smmu[0]=flaw==CLIENTPD ? 0x230407 : 0x230406;
    hw.smmu[0x20/4]=0x4c017e06;
    hw.smmu[0x24/4]=flaw==PAGE64K ? 0xa0000005 : 0x20000005;
    if (flaw==STREAM_TAKEN) hw.smmu[0x800/4+5]=0x80000002;
    if (flaw==BANK_TAKEN) hw.smmu[0x9000/4]=1;
    hw.clock=1;
    inputs();
}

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
    {CLIENTPD,CORAL_STEP_SMMU,0},{STREAM_TAKEN,CORAL_STEP_SMMU,0},{BANK_TAKEN,CORAL_STEP_SMMU,0},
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
    limits();
    deaths();
    puts("GPU core PASS");
}
