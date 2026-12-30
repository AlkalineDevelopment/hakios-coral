// SPDX-License-Identifier: MIT
// The blocks behind the GPU driver, small but strict: an access that real
// silicon would never answer aborts, addresses go through the page tables the
// driver wrote, and the ring is executed. Every step can be broken.
#pragma once
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../drivers/coral_gpu_core.h"

enum { OK, BAD_AHB, NO_GCC, GX_ALREADY, NO_RAIL, BAD_FUSE, NO_CX, NO_SNOC, NO_RCG, NO_CXO, GMU_RUNS,
       CLIENTPD, PASS_THROUGH, STREAM_TAKEN, BANK_TAKEN, PAGE64K, TLB_STUCK, SMR_DROPS, SEQ_DROPS, TCM_DROPS, NO_RESULT,
       GMU_FAULTS, NO_HFI, NO_ACK, NACK, NO_GX, GX_HALF, REGS_DROP, NO_INIT, CP_FAULTS, ZAP_INIT, ZAP_MEM,
       ZAP_AUTH, ZAP_ANSWER, STAYS_SECURE, NO_FENCE, WRONG_WORD, LAST_PAGE, HANG_NOW, HALT_STUCK, RESUME_FAILS, KEEP_STUCK, KEEP_TAKEN, FLAWS };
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
    uint32_t itcm[4096],dtcm[4096],keep[KEEP_BYTES/4];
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
    // Shared, accessed, and attribute 0 or, for a client's buffer when the GPU has its slice, 3
    const bool kept=(hw.gpu[GBIF_SLICE]&0x1ffffff)==(12|12<<5|12<<10|12<<15|12<<20) && hw.keep[12*0x1000/4+1]==1;
    assert((entry&0x700)==(CORAL_PTE_SHARED|CORAL_PTE_USED) && (entry&0x1c)==(bank==GPU_BANK && va>=CORAL_GPU_VA && kept ? CORAL_PTE_KEPT : 0));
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
            assert(p[0]==(EVENT_FLUSH|EVENT_RINGS));
            if (flaw!=NO_FENCE) store(GPU_BANK,(uint64_t)p[2]<<32|p[1],p[3],false);
            if (hw.gpu[RBBM_MASK]&RBBM_DONE) hw.gpu[RBBM_INT]|=RBBM_DONE;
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
    if (a>=KEEP && a<KEEP+KEEP_BYTES) return &hw.keep[(a-KEEP)/4];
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
    assert(hw.gx || (n>=0x3c02 && n<=0x3c06));      // The bus side is on CX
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
    if (a>=KEEP && a<KEEP+KEEP_BYTES) {
        const uint32_t slice=(a-KEEP)/0x1000,off=(a-KEEP)&0xfff;
        *p=v;
        if (slice>=32) { assert(slice==0x21 && off/8>=11 && off/8<=12 && !(hw.keep[off/8*0x400+1]&1)); return; }
        assert(!off && (slice==11 || slice==12) && (v&~1u)==2);
        // It takes effect when the lowest bit goes away, and with its size set
        if (!(v&1)) { assert(hw.keep[(0x21004+8*slice)/4]==(slice==12 ? 10240u<<16|0x18 : 2048u<<16|0x18) && hw.keep[(0x21000+8*slice)/4]==0xfff0000); hw.keep[slice*0x400+1]=flaw==KEEP_STUCK ? 2 : 1; }
        return;
    }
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
    if (a==GPU_REG(RBBM_CLEAR)) hw.gpu[RBBM_INT]&=~v;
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
    static const uint32_t name[3][3]={{0x2e786667,0x6c766c,0x30050},{0x6c2e7863,0x6c76,0x30000},{0x6c2e786d,0x6c76,0x30010}};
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
    if (flaw==KEEP_TAKEN) { hw.keep[12*0x400+1]=1; hw.keep[(0x21004+8*12)/4]=1; }       // On, and of another size
    hw.gcc[0]=flaw==BAD_AHB || flaw==NO_GCC ? 0x80000000 : 1;
    hw.gcc[1]=hw.gcc[2]=hw.gcc[3]=0x80000000;
    hw.cc[0x106c/4]=1;
    hw.cc[0x100c/4]=flaw==GX_ALREADY ? 0x80000000 : 1;
    hw.cc[0x1078/4]=hw.cc[0x109c/4]=hw.cc[0x1098/4]=0x80000000;
    hw.gmu[GMU_RESET]=flaw!=GMU_RUNS;
    hw.smmu[0]=flaw==CLIENTPD ? 0x230407 : flaw==PASS_THROUGH ? 0x230006 : 0x230406;
    hw.smmu[0x20/4]=0x4c017e06;
    hw.smmu[0x24/4]=flaw==PAGE64K ? 0xa0000005 : 0x20000005;
    if (flaw==STREAM_TAKEN) hw.smmu[0x800/4+5]=0x80000002;
    if (flaw==BANK_TAKEN) hw.smmu[0x9000/4]=1;
    hw.clock=1;
    inputs();
}

