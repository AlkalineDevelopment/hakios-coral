// SPDX-License-Identifier: MIT
// The way of what iOS plays to the pins (HakiOS's board/sound.c with
// patches/0081, as drivers/coral_sound.c includes it) against a model of the
// audio DSP's services, the pin controller and the SMMU. Every number the DSP
// is told is compared with the factory device tree's here.
#include "kernel_shim.h"
#include "kernel.h"
#include <sys/board/audio.h>

enum { TLMM=0x03d00000, SMMU=0x15000000, SMMU_BYTES=0x100000, STREAM=0x1b21, CONTEXTS=SMMU+0x80000 };
enum { GOOD, NO_ANSWER, CLOCK_REFUSED, PORT_REFUSED, PATH_REFUSED, STREAM_TAKEN, NO_MATCH, NOTHING_BACK, WRITE_ERRORS, STILL_PINS, PASSED } fault;

lck_mtx_t hakios_smmu_lock={PTHREAD_MUTEX_INITIALIZER};

// ---- the pins and the SMMU -------------------------------------------------
static uint32_t pin[200][2],smmu[SMMU_BYTES/4],first_smmu[SMMU_BYTES/4],toggles;
static bool clock_runs,port_runs;
static bool ours(unsigned n) { return n==131 || (n>=133 && n<=135); }
uint32_t hakios_test_rd(vm_offset_t a)
{
    if (a>=TLMM && a<TLMM+0x100000) {
        unsigned n=(unsigned)(a-TLMM)/0x1000,r=a&0xfff;
        NEED(ours(n) && (r==0 || r==4));
        if (r==4 && (n==133 || n==134) && clock_runs && port_runs && fault!=STILL_PINS) return (++toggles>>(n==134 ? 5 : 0))&1;
        return pin[n][r/4];
    }
    NEED(a>=SMMU && a<SMMU+SMMU_BYTES);
    return smmu[(a-SMMU)/4];
}
void hakios_test_wr(vm_offset_t a,uint32_t v)
{
    if (a>=TLMM && a<TLMM+0x100000) {
        unsigned n=(unsigned)(a-TLMM)/0x1000,r=a&0xfff;
        NEED(ours(n) && (r==0 || r==4));                // Never the amplifiers' resets: 35 and 148
        pin[n][r/4]=v;
        return;
    }
    NEED(a>=SMMU && a<SMMU+SMMU_BYTES);
    uint32_t o=(uint32_t)(a-SMMU);
    // The one free match register, and the one free context.
    NEED(o==0x800+4*4 || o==0xc00+4*4 || o==0x1000+4*4 || o==0x1800+4*4 || (o>=0x84000 && o<0x85000));
    smmu[o/4]=v;
}
vm_offset_t ml_io_map(vm_offset_t p,vm_size_t n) { (void)n; return p; }
uint64_t kvtophys(vm_offset_t a) { return a; }

// What the DSP reads at one of its addresses.
static const void *dsp_reads(uint64_t at)
{
    if (fault==PASSED) { NEED(at>>32<<32==((uint64_t)1<<32|(at>>32<<32))); return (const void *)(uintptr_t)(at&~((uint64_t)1<<32)); }
    NEED(at>>32==1);                                    // The stream's low bits
    NEED(smmu[(0x800+16)/4]==(1u<<31|STREAM) && (smmu[(0xc00+16)/4]&0x300ff)==4 && smmu[0x84000/4]&1);
    uint64_t a=at&0xffffffff,t=(smmu[0x84020/4]|(uint64_t)smmu[0x84024/4]<<32)&0xfffffffff000ull;
    for (int shift=30;shift>=12;shift-=9) {
        uint64_t e=((const uint64_t *)(uintptr_t)t)[a>>shift&511];
        NEED((e&3)==3);
        t=e&0xfffffffff000ull;
    }
    return (const uint8_t *)(uintptr_t)t+(a&4095);
}

// ---- the DSP's services ----------------------------------------------------
static hakios_apr_events_t events_to;
static bool group_runs,mapped_now,path_open,stream_opened,routed,formatted,runs;
static unsigned sent,done,tone_frames,commands;
static uint32_t loudest;
static struct { uint32_t token; bool there; } queue[16];
static pthread_mutex_t dsp=PTHREAD_MUTEX_INITIALIZER;
static bool eq(const void *p,uint32_t n,const void *q,uint32_t m) { return n==m && !memcmp(p,q,n); }

static uint32_t afe(uint32_t opcode,const uint8_t *p,uint32_t n)
{
    static const uint32_t rate=48000*32*4;
    if (opcode==0x100f3) {                              // A parameter of the service: the clock or the group
        const uint32_t *w=(const uint32_t *)(const void *)p;
        NEED(w[0]==n-16 && !w[1] && !w[2] && !w[3]);
        if (w[5]==0x10290) {
            uint32_t want[]={1,0x204,rate,1,w[11]};
            NEED(w[4]==0x1028f && (w[11]==1 || !w[11]) && eq(p+28,n-28,want,20));
            if (fault==CLOCK_REFUSED) return 3;
            clock_runs=w[11];
        } else if (w[5]==0x1029e) {
            uint32_t want[]={1,0x9120,0x9022u<<16|0x9020,~0u,~0u,~0u,4,48000,32,32u<<16|4,15};
            NEED(w[4]==0x10254 && clock_runs && eq(p+28,n-28,want,sizeof(want)));
        } else {
            NEED(w[4]==0x10254 && w[5]==0x10256 && (w[7]&0xffff)==0x9120 && w[7]>>17==0);
            group_runs=w[7]>>16;
        }
    } else if (opcode==0x100ef) {
        const uint32_t *w=(const uint32_t *)(const void *)(p+16);
        NEED(((const uint16_t *)(const void *)p)[0]==0x9020 && group_runs && !port_runs);
        if (w[1]==0x1029d) {
            // Two channels of 32 bits, short sync of our own, not inverted, one bit late, four slots.
            uint32_t want[]={1,2,48000,32,0,4u<<16|1,0,32u<<16|1,15};
            NEED(w[0]==0x1020c && eq(w+3,n-28,want,sizeof(want)));
        } else {
            uint32_t want[]={1,32u<<16|2,0,4u<<16,~0u,~0u,~0u};
            NEED(w[0]==0x1028a && w[1]==0x10297 && eq(w+3,n-28,want,sizeof(want)));
        }
        if (fault==PORT_REFUSED) return 2;
    } else {
        NEED((opcode==0x100e5 || opcode==0x100e6) && eq(p,n,(uint16_t[]){0x9020,0},4));
        NEED(pin[133][0]==(1u<<2|3u<<6|1u<<9) && pin[134][0]==(1u<<2|3u<<6|1u<<9) && pin[131][0]==(1u<<2|3u<<6));
        port_runs=opcode==0x100e5;
    }
    return 0;
}
bool coral_dsp_apr(uint8_t service,uint16_t port,uint32_t token,uint32_t opcode,const void *payload,uint32_t n,uint32_t ms,
                   struct hakios_apr_answer *a)
{
    const uint32_t *w=payload;
    bool ok=true;
    pthread_mutex_lock(&dsp);
    commands++;
    if (fault==NO_ANSWER && commands==3) { pthread_mutex_unlock(&dsp); return false; }
    if (a) *a=(struct hakios_apr_answer){.opcode=0x110e8,.words={opcode}};
    if (service==4) { uint32_t r=afe(opcode,payload,n); a->words[1]=r; }
    else if (service==8 && opcode==0x10326) {
        NEED(port_runs && port==0x9020 && w[1]==(0xffffu<<16|0x9020) && w[2]==0x10312 && w[3]==(24u<<16|2) && w[4]==48000);
        a->opcode=0x10329;
        a->words[0]=fault==PATH_REFUSED ? 2 : 0;
        a->words[1]=5;
        path_open=fault!=PATH_REFUSED;
    } else if (service==8 && opcode==0x10327) { NEED(port==5 && path_open && !stream_opened); path_open=false; }
    else if (service==8) { NEED(opcode==0x10325 && path_open && stream_opened && w[2]==(1u<<16|1) && (w[3]&0xffff)==5); routed=true; }
    else {
        NEED(service==7);
        switch (opcode) {
        case 0x10d92: NEED((w[0]&0xffff)==3 && w[4]==8*4096 && dsp_reads(w[2]|(uint64_t)w[3]<<32)); mapped_now=true; a->opcode=0x10d93; a->words[0]=0x77; break;
        case 0x10d94: NEED(w[0]==0x77 && !stream_opened); mapped_now=false; break;
        case 0x10db3: NEED(port==0x101 && w[1]==16u<<16 && w[3]==0x10da5); stream_opened=true; break;
        case 0x10bcd: NEED(stream_opened); stream_opened=runs=false; for (unsigned i=0;i<16;i++) queue[i].there=false; break;
        case 0x10d98: NEED(routed && w[1]==(16u<<16|2) && w[2]==48000); formatted=true; break;
        case 0x10daa: NEED(formatted); runs=true; break;
        case 0x10dab: {
            NEED(runs && !ms && w[2]==0x77 && w[3]==3840 && (token&31)<8 && token>>31 && w[4]==(token&31));
            const int16_t *x=dsp_reads(w[0]|(uint64_t)w[1]<<32);
            for (unsigned i=0;i<1920;i++) { uint32_t v=(uint32_t)abs(x[i]); if (v>loudest) loudest=v; tone_frames+=v>8; }
            queue[token&31].token=token;
            queue[token&31].there=true;
            sent++;
            break;
        }
        default: NEED(!"an ASM command");
        }
    }
    pthread_mutex_unlock(&dsp);
    return ok;
}
void coral_dsp_apr_events(hakios_apr_events_t h);
void coral_dsp_apr_events(hakios_apr_events_t h) { events_to=h; }
// A period every 20 ms of the test's time.
static void *plays(void *unused)
{
    (void)unused;
    for (unsigned next=0;;) {
        delay_for_interval(20,NSEC_PER_MSEC);
        if (fault==NOTHING_BACK) continue;
        pthread_mutex_lock(&dsp);
        bool there=runs && queue[next].there;
        uint32_t token=queue[next].token;
        if (there) { queue[next].there=false; next=(next+1)%8; done++; }
        else if (!runs) next=0;
        hakios_apr_events_t to=events_to;
        pthread_mutex_unlock(&dsp);
        if (there && to) NEED(to(7,0x101,0x10d99,token,(uint32_t[4]){0,0,0,fault==WRITE_ERRORS && done%3==0},16));
    }
    return NULL;
}

// ---- iOS's side and the guard ----------------------------------------------
static hakios_audio_sink_t sink;
void hakios_audio_set_sink(const char *name,hakios_audio_sink_t s) { (void)name; sink=s; }
bool hakios_audio_volume(uint32_t *below,bool *muted,uint32_t *generation) { *below=0; *muted=false; *generation=1; return true; }
bool hakios_audio_recording_fed(void) { return false; }
void hakios_audio_record_fed(const int16_t *f,uint32_t n) { (void)f,(void)n; }
static unsigned guarded;
void hakios_guard_configure(bool hpf,uint32_t gain) { NEED(hpf && !gain); }
static volatile uint32_t guard_at;
void hakios_guard_attenuation(uint32_t below) { guard_at=below; }
void hakios_guard_monitor(uint32_t below) { (void)below; }
void hakios_guard_process(int16_t *f,uint32_t n) { (void)f; NEED(n==960); guarded++; }
void hakios_guard_take_report(struct hakios_guard_report *r) { memset(r,0,sizeof(*r)); }
int hakios_guard_decibels(uint64_t r) { (void)r; return 0; }
void clock_get_calendar_microtime(unsigned long *s,unsigned *us);
void clock_get_calendar_microtime(unsigned long *s,unsigned *us) { *s=0; *us=0; }
typedef unsigned long clock_sec_t;
typedef unsigned clock_usec_t;
#define OSMemoryBarrier() __atomic_thread_fence(__ATOMIC_SEQ_CST)

#pragma clang diagnostic ignored "-Wformat"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#include "coral_sound.c"

static void given_back(void)
{
    NEED(!clock_runs && !group_runs && !port_runs && !path_open && !stream_opened && !mapped_now && !events_to && !sink);
    for (unsigned n=0;n<200;n++) NEED(pin[n][0]==(ours(n) ? 1+n : 0) && pin[n][1]==(ours(n) ? 2u : 0));
    // Match register and translation as they were found.
    NEED(!memcmp(smmu,first_smmu,0x1000) && smmu[0x84000/4]==first_smmu[0x84000/4]);
}

int main(int argc,char **argv)
{
    pthread_t t;
    fault=argc>1 ? (unsigned)atoi(argv[1]) : GOOD;
    for (unsigned n=0;n<200;n++) if (ours(n)) { pin[n][0]=1+n; pin[n][1]=2; }
    smmu[0x20/4]=94;
    smmu[0x24/4]=6u<<28|56;
    for (unsigned i=0;i<94;i++) if (i<4 || fault==NO_MATCH) {
        smmu[(0x800+4*i)/4]=1u<<31|(0x300+i*0x20);
        smmu[(0xc00+4*i)/4]=i%56;
    }
    if (fault==STREAM_TAKEN || fault==PASSED) {
        smmu[0x808/4]=1u<<31|0x1f<<16|0x1b20;
        smmu[0xc08/4]=fault==PASSED ? 1u<<16 : 2;
    }
    memcpy(first_smmu,smmu,sizeof(smmu));
    pthread_create(&t,NULL,plays,NULL);
    NEED(!coral_sound_run(3) && !coral_sound_run(5) && !commands);
    NEED(!coral_sound_loud(5) && !coral_sound_loud(103) && loud_below==128);
    unsigned level=fault==NO_ANSWER || fault==CLOCK_REFUSED || fault==PORT_REFUSED || fault==STILL_PINS ? 1 : 2;
    NEED(coral_sound_run(level));
    UNTIL(said("sound: LEVEL DONE") || said("sound: STOPPED SHORT"));
    given_back();
    switch (fault) {
    case GOOD: case PASSED:
        NEED(said("THE TDM CLOCK AND FRAME SYNC RUN") && said("LEVEL DONE") && sent>80 && sent==done && loudest==3277);
        NEED(said("the amplifiers off: nothing to hear"));
        if (fault==PASSED) break;
        // Again, now what iOS plays: its samples come out at the DSP, silence between them.
        sent=done=tone_frames=loudest=0;
        NEED(coral_sound_run(4));
        UNTIL(sink);
        UNTIL(sent>40 && !loudest);
        NEED(!coral_sound_run(1));                      // Not two at once
        int16_t wave[2*480];
        for (unsigned i=0;i<960;i++) wave[i]=i&1 ? -12345 : 12345;
        for (unsigned i=0;i<20;i++) NEED(sink(wave,480)==480);
        UNTIL(tone_frames==2*480*20 && loudest==12345);
        NEED(coral_sound_loud(30));                     // Louder while it plays
        UNTIL(said("which is 30.000 dB under Android's level") && guard_at==240);
        NEED(guarded>40 && coral_sound_run(0) && said("everything of the sound's is stopped"));
        given_back();
        NEED(coral_sound_run(1));
        UNTIL(port_runs);
        coral_sound_down();                             // The DSP goes off meanwhile
        given_back();
        break;
    case NO_ANSWER: NEED(said("NO ANSWER") && said("STOPPED SHORT")); break;
    case CLOCK_REFUSED: NEED(said("REFUSED: unsupported") && said("STOPPED SHORT") && commands==1); break;
    case PORT_REFUSED: NEED(said("REFUSED: bad parameter") && said("STOPPED SHORT") && !said("the port, started")); break;
    case PATH_REFUSED: NEED(said("the device path: REFUSED") && said("STOPPED SHORT") && !sent); break;
    case STREAM_TAKEN: NEED(said("is left alone") && said("STOPPED SHORT") && !commands); break;
    case NO_MATCH: NEED(said("no match register or no context left") && !commands); break;
    case NOTHING_BACK: NEED(said("NO PERIOD BACK IN A SECOND") && said("STOPPED SHORT")); break;
    case WRITE_ERRORS: NEED(said("with an error") && write_errors); break;
    case STILL_PINS: NEED(said("DO NOT SHOW A RUNNING TDM CLOCK")); break;
    }
    PASS("SOUND PASS %d\n",(int)fault);
}
