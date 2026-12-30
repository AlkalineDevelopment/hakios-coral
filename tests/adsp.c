// SPDX-License-Identifier: MIT
// The audio DSP's driver (HakiOS's board/adsp.c with patches/0068 and 0080, as
// drivers/coral_audio.c includes it) against a model of what it talks to: the
// shared memory, the always-on processor's mailbox, the sequencer of RPMh,
// TrustZone and the DSP with its SMP2P words, GLINK queues, QRTR and APR.
#include "kernel_shim.h"
#include "board.h"
#include <sys/board/input.h>
#include "kernel.h"
#define hakios_scm_call unused_scm_call
#include "scm.h"
#undef hakios_scm_call
#include "smem.h"
#include "smp2p.h"
#include "glink_queue.h"
#include "ipc.h"
#define image database_image
#include "cmd_db_image.h"
static void *database(void)
{
    static const uint16_t cx[]={0,16,48,64,128,192,224,256,320,384,416},none[]={0};
    empty();
    slave(0,3,(struct resource[]){{"cx.lvl",0x30000,cx,sizeof(cx)},{"lcx.lvl",0x30010,cx,sizeof(cx)},
        {"lmx.lvl",0x30020,cx,sizeof(cx)},{"xo.lvl",0x30070,none,sizeof(none)}},4);
    return DB;
}
#undef image

enum { SMEM=0x86000000, SMEM_BYTES=0x200000, AOSS=0x0c300000, DOORBELL=0x17c00000, RSC=0x18220000, LOCK=0x01f43000,
       CMD_DB=0x85f20000, MEMORY=0x8be00000, MEMORY_BYTES=0x01e00000, PARTITION=0x10000, OTHER=0x80000, EDGE=0x40000 };

enum { GOOD, LOOKS, NO_PARTITION, BAD_FILE, MAILBOX_DEAD, MAILBOX_FULL, HEADER_REFUSED, START_REFUSED, SILENT, CRASHES, LATE_QUEUE,
       OWN_DESCRIPTOR, SERVICES_DOWN, SEQUENCER_BUSY, NO_STOP_ACK, LOCK_HELD } fault;

static uint8_t *smem_bytes,*memory;
static void *commands;
static struct hakios_board phone;
const struct hakios_board *hakios_board(void) { return &phone; }
bool hakios_board_has(uint32_t feature) { return feature==HAKIOS_HAS_ADSP; }

lck_mtx_t hakios_aop_mailbox_lock={PTHREAD_MUTEX_INITIALIZER},hakios_smem_alloc_lock={PTHREAD_MUTEX_INITIALIZER};
static lck_mtx_t rpmh_lock={PTHREAD_MUTEX_INITIALIZER},secure_lock={PTHREAD_MUTEX_INITIALIZER};
static bool rpmh_held,secure_held;
void hakios_rpmh_lock(void) { lck_mtx_lock(&rpmh_lock); rpmh_held=true; }
void hakios_rpmh_unlock(void) { rpmh_held=false; lck_mtx_unlock(&rpmh_lock); }
void coral_secure_lock(void) { lck_mtx_lock(&secure_lock); secure_held=true; }
void coral_secure_unlock(void) { secure_held=false; lck_mtx_unlock(&secure_lock); }
unsigned coral_lmh_ready(void) { return 1; }
static unsigned sound_downs,sound_level;
void coral_sound_down(void);
void coral_sound_down(void) { sound_downs++; }
void coral_sound_quiesce(void);
void coral_sound_quiesce(void) {}
bool coral_sound_run(unsigned level);
bool coral_sound_run(unsigned level) { sound_level=level; return level!=3; }
void hakios_battery_report(const struct hakios_battery_state *b) { (void)b; NEED(!"the battery is not the audio DSP's here"); }
const uint8_t *hakios_image_file(const char *d,const char *n,uint64_t *s,int *k) { (void)d,(void)n,(void)s,(void)k; return NULL; }
void loader_return(void) { NEED(!"never back to the loader"); }

// ---- what the driver has done ----------------------------------------------
static unsigned writes,rings_aop,rings_glink,rings_smp2p,on,off,pas_header,pas_place,pas_start,pas_stop,votes;
static uint32_t cx_vote,xo_vote;
static bool running,header_known,place_known;

// ---- the shared memory -----------------------------------------------------
static void put32(uint32_t at,uint32_t v) { __atomic_store_n((uint32_t *)(void *)(smem_bytes+at),v,__ATOMIC_SEQ_CST); }
static uint32_t get32(uint32_t at) { return __atomic_load_n((uint32_t *)(void *)(smem_bytes+at),__ATOMIC_SEQ_CST); }
static void partition(unsigned i,uint32_t at,uint16_t other)
{
    struct smem_table t={.magic={'$','T','O','C'},.version=1,.count=i+1};
    struct smem_table_entry e={.offset=at,.size=EDGE,.host0=0,.host1=other,.cacheline=64};
    struct smem_partition p={.magic={'$','P','R','T'},.host0=0,.host1=other,.size=EDGE,.free_uncached=sizeof(p),.free_cached=EDGE};
    memcpy(smem_bytes+SMEM_BYTES-0x1000,&t,sizeof(t));
    memcpy(smem_bytes+SMEM_BYTES-0x1000+sizeof(t)+i*sizeof(e),&e,sizeof(e));
    memcpy(smem_bytes+at,&p,sizeof(p));
}
static uint32_t item_at(uint16_t item,uint32_t *bytes)
{
    struct smem_item found[32];
    unsigned n=hakios_smem_items(&(struct hakios_smem){smem_bytes,SMEM_BYTES},PARTITION,64,found,32);
    for (unsigned i=0;i<n;i++) if (found[i].item==item) { *bytes=found[i].size; return found[i].offset; }
    return 0;
}
static uint32_t item_new(uint16_t item,uint32_t bytes)
{
    struct smem_partition p;
    memcpy(&p,smem_bytes+PARTITION,sizeof(p));
    uint32_t padded=(bytes+7)&~7u,at=PARTITION+p.free_uncached;
    struct smem_entry e={.canary=SMEM_CANARY,.item=item,.size=padded,.padding_data=(uint16_t)(padded-bytes)};
    memcpy(smem_bytes+at,&e,sizeof(e));
    memset(smem_bytes+at+sizeof(e),0,padded);
    p.free_uncached+=sizeof(e)+padded;
    memcpy(smem_bytes+PARTITION,&p,sizeof(p));
    return at+sizeof(e);
}

// ---- the DSP ---------------------------------------------------------------
enum { FIFO=0x4000 };
static struct {
    uint32_t words,descriptor,fifo,read;
    bool version,qrtr_hello;
} peer;
// Its two interrupts here, SPI 156 for GLINK and 158 for SMP2P. In one case there are none to be had.
static void (*volatile rings_to[2])(void *context,uint32_t intid);
kern_return_t gic_v3_spi_attach(uint32_t intid,bool edge,void (*handler)(void *context,uint32_t intid),void *context);
kern_return_t gic_v3_spi_attach(uint32_t intid,bool edge,void (*handler)(void *context,uint32_t intid),void *context)
{
    NEED(edge && !context && (intid==188 || intid==190) && !rings_to[intid==190]);
    if (fault==OWN_DESCRIPTOR && intid==190) return 5;
    rings_to[intid==190]=handler;
    return KERN_SUCCESS;
}
void gic_v3_spi_detach(uint32_t intid);
void gic_v3_spi_detach(uint32_t intid) { NEED(rings_to[intid==190]); rings_to[intid==190]=NULL; }
static void peer_rings(unsigned n) { void (*to)(void *,uint32_t)=rings_to[n]; if (to) to(NULL,n ? 190 : 188); }
static void peer_state(uint32_t v) { put32(peer.words+SMP2P_AT_VALUE(0),v); peer_rings(1); }
static void peer_say(uint16_t command,uint16_t a,uint32_t b,const void *more,uint32_t bytes)
{
    struct glink_message m={command,a,b};
    uint32_t head=get32(peer.descriptor+GLINK_THEIR_HEAD);
    head+=glink_queue_put(smem_bytes+peer.fifo,FIFO,head,&m,sizeof(m),more,bytes);
    put32(peer.descriptor+GLINK_THEIR_HEAD,head%FIFO);
    peer_rings(0);
}
static void peer_open(uint16_t channel,const char *name)
{
    char text[40]={0};
    strlcpy(text,name,sizeof(text));
    peer_say(GLINK_OPEN,channel,(uint32_t)strlen(name)+1,text,((uint32_t)strlen(name)+8)&~7u);
}
static unsigned peer_intent[8];
static void peer_data(uint16_t channel,const void *data,uint32_t bytes)
{
    uint8_t more[600]={0};
    memcpy(more,(uint32_t[2]){bytes,0},8);
    memcpy(more+8,data,bytes);
    peer_say(GLINK_DATA,channel,++peer_intent[channel]%5+1,more,(8+bytes+7)&~7u);
}
static void peer_apr(const uint32_t *q)
{
    // field and size, from, to, token, opcode
    NEED((q[0]>>16)==20 && (q[1]&0xffff)==(5<<8|3) && (q[2]&0xffff)==(4<<8|3));
    uint32_t a[9]={q[0],q[2],q[1],q[3],0x1290d,fault!=SERVICES_DOWN};
    uint32_t n=24;
    if (q[4]==0x12905) { a[4]=0x12906; a[5]=0x20009; a[6]=4; a[7]=7; a[8]=8; n=36; }
    else NEED(q[4]==0x1290c);
    a[0]=(q[0]&0xffff)|n<<16;
    peer_data(4,a,n);
}
static void peer_glink(void)
{
    uint32_t size;
    if (!running || fault==SILENT || fault==CRASHES) return;
    if (!peer.descriptor) peer.descriptor=item_at(478,&size);
    uint32_t ours=item_at(479,&size);
    if (!peer.descriptor || !ours) return;
    NEED(size==FIFO);
    if (!peer.fifo && get32(peer.descriptor+GLINK_OUR_HEAD)) peer.fifo=item_new(480,FIFO);
    while (peer.read!=get32(peer.descriptor+GLINK_OUR_HEAD)) {
        struct glink_message m;
        uint32_t words[2]={0,0};
        uint8_t data[1024];
        const uint8_t *q=smem_bytes+ours;
        glink_queue_peek(q,FIFO,peer.read,0,&m,sizeof(m));
        if (m.command==GLINK_DATA || m.command==GLINK_INTENT) glink_queue_peek(q,FIFO,peer.read,8,words,8);
        uint32_t whole=(uint32_t)glink_message_length(&m,words[0]);
        switch (m.command) {
        case GLINK_VERSION:
            peer_say(GLINK_VERSION_ACK,1,m.param2,NULL,0);
            peer_say(GLINK_VERSION,1,1,NULL,0);
            break;
        case GLINK_VERSION_ACK:
            peer_open(3,"IPCRTR");
            peer_open(4,"apr_audio_svc");
            peer_open(5,"fastrpcglink-apps-dsp");
            peer_open(6,"glink_ssr");
            break;
        case GLINK_OPEN: peer_say(GLINK_OPEN_ACK,m.param1,0,NULL,0); break;
        case GLINK_OPEN_ACK:
            if (m.param1==3 || m.param1==4)
                for (uint32_t i=0;i<4;i++) peer_say(GLINK_INTENT,m.param1,1,(uint32_t[2]){0x400,i+1},8);
            NEED(m.param1!=6);                      // A channel nobody here speaks
            break;
        case GLINK_INTENT:
            // Once the first channel may be written into, the router says hello.
            if (m.param1==1 && !peer.qrtr_hello && words[1]==5) {
                uint32_t hello[13]={1,2,5,0xfffffffe,0,20,1,0xfffffffe,2};
                peer.qrtr_hello=true;
                peer_data(3,hello,sizeof(hello));
            }
            break;
        case GLINK_DATA:
            NEED(words[0]<=sizeof(data));
            glink_queue_peek(q,FIFO,peer.read,16,data,words[0]);
            peer_say(GLINK_DONE_REUSE,m.param1==2 ? 4 : 3,m.param2,NULL,0);
            if (m.param1==2) peer_apr((const uint32_t *)(const void *)data);
            break;
        default: break;
        }
        peer.read=glink_queue_after(peer.read,whole,FIFO);
    }
    put32(peer.descriptor+GLINK_OUR_TAIL,peer.read);
}
static void peer_begin(void)
{
    uint32_t size,ours=item_at(429,&size);
    running=true;
    if (fault==SILENT) return;
    // The host's words are there before the DSP is let go, with one entry.
    NEED(ours && get32(ours)==SMP2P_MAGIC && get32(ours+8)==2u<<16 && get32(ours+12)==(16|1u<<16) &&
         !strcmp((char *)smem_bytes+ours+SMP2P_AT_NAME(0),"master-kernel"));
    if (!peer.words) peer.words=item_new(443,sizeof(struct smp2p));
    struct smp2p w={.magic=SMP2P_MAGIC,.version=1|SMP2P_RESTART_ACKS<<8,.local=2,.remote=0,.total=16,.valid=1};
    strcpy(w.entry[0].name,"slave-kernel");
    w.entry[0].value=2|4;
    if (fault==CRASHES) {
        uint32_t last=item_new(423,64);
        strcpy((char *)smem_bytes+last,"err_qdi.c:1054:EF:audio");
        w.entry[0].value=1;
    }
    if (!peer.descriptor && fault!=LATE_QUEUE && fault!=OWN_DESCRIPTOR) {
        peer.descriptor=item_new(478,GLINK_DESCRIPTOR_SIZE);
        peer.fifo=item_new(480,FIFO);
    }
    if (fault==LATE_QUEUE) peer.descriptor=item_new(478,GLINK_DESCRIPTOR_SIZE);
    memcpy(smem_bytes+peer.words,&w,sizeof(w));
}
static void peer_smp2p(void)
{
    uint32_t size,ours=item_at(429,&size);
    if (running && peer.words && ours && get32(ours+SMP2P_AT_VALUE(0))&1 && fault!=NO_STOP_ACK) peer_state(2|4|8);
}

// ---- the always-on processor -----------------------------------------------
static uint32_t mail[0x100],seq[0x400],lock_word;
enum { BOX=0x100 };
static void aop(void)
{
    if (fault==MAILBOX_DEAD) return;
    mail[QMP_OUR_LINK_ACK/4]=mail[QMP_OUR_LINK/4];
    if (mail[QMP_OUR_CHANNEL/4]==QMP_UP) {
        mail[QMP_THEIR_CHANNEL/4]=QMP_UP;
        if (mail[QMP_THEIR_CHANNEL_ACK/4]==QMP_UP) mail[QMP_OUR_CHANNEL_ACK/4]=QMP_UP;
    }
    if (!mail[BOX/4] || fault==MAILBOX_FULL) return;
    char text[65]={0};
    memcpy(text,&mail[BOX/4+1],64);
    if (!strcmp(text,"{class: image, res: load_state, name: adsp, val: on}")) on++;
    else if (!strcmp(text,"{class: image, res: load_state, name: adsp, val: off}")) off++;
    else NEED(!"a message for the audio DSP alone");
    mail[BOX/4]=0;
}
static void sequencer(void)
{
    // Slot 0: two writes, each waited for.
    uint32_t *t=seq+0xd00/4;
    if (t[0x14/4]!=(1u<<16|1u<<24)) return;
    NEED(rpmh_held && t[0x10/4]==3 && t[0x1c/4]==3);
    for (unsigned c=0;c<2;c++) {
        uint32_t *m=t+(0x30+20*c)/4;
        NEED(m[0]==0x10108);
        if (m[1]==0x30000) cx_vote=m[2];
        else if (m[1]==0x30070) xo_vote=m[2];
        else NEED(!"a rail that is not the audio DSP's");
        m[3]=0x10100;
    }
    votes++;
    t[4/4]|=1;
}

uint32_t hakios_test_rd(vm_offset_t a)
{
    if (a>=(vm_offset_t)smem_bytes && a<(vm_offset_t)smem_bytes+SMEM_BYTES) return get32((uint32_t)(a-(vm_offset_t)smem_bytes));
    if (a>=AOSS && a<AOSS+0x400) return mail[(a-AOSS)/4];
    if (a>=RSC && a<RSC+0x1000) {
        if (a-RSC==0xd00+0x18) return fault!=SEQUENCER_BUSY;
        return seq[(a-RSC)/4];
    }
    if (a==LOCK) return fault==LOCK_HELD ? 9 : lock_word;
    NEED(!"a register the driver may read");
    return 0;
}
void hakios_test_wr(vm_offset_t a,uint32_t v)
{
    static pthread_mutex_t one=PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&one);
    writes++;
    if (a>=(vm_offset_t)smem_bytes+PARTITION && a<(vm_offset_t)smem_bytes+PARTITION+EDGE) put32((uint32_t)(a-(vm_offset_t)smem_bytes),v);
    else if (a>=AOSS && a<AOSS+0x400) mail[(a-AOSS)/4]=v;
    else if (a>=RSC+0xd00 && a<RSC+0xd00+672) {
        if (a-RSC==0xd08) seq[0xd04/4]&=~v;
        else seq[(a-RSC)/4]=v;
        if (a-RSC==0xd14) sequencer();
    } else if (a==LOCK) { if (!v || !lock_word) lock_word=v; }
    else if (a==DOORBELL+0xc) {
        // Never a bit of another processor: the sensors' are 24 and 26.
        if (v==1) { rings_aop++; aop(); }
        else if (v==1u<<8) { rings_glink++; peer_glink(); }
        else if (v==1u<<10) { rings_smp2p++; peer_smp2p(); }
        else NEED(!"a doorbell that is the audio DSP's");
    } else NEED(!"a register the driver may write");
    pthread_mutex_unlock(&one);
}
vm_offset_t ml_io_map(vm_offset_t p,vm_size_t n) { (void)n; return p; }
void ml_io_unmap(vm_offset_t a,vm_size_t n) { (void)a,(void)n; }
vm_offset_t ml_io_map_unmappable(vm_offset_t p,vm_size_t n,unsigned f)
{
    (void)f;
    if (p==SMEM && n==SMEM_BYTES) return (vm_offset_t)smem_bytes;
    if (p==CMD_DB) return (vm_offset_t)commands;
    NEED(p==MEMORY && n==MEMORY_BYTES && !running);
    return (vm_offset_t)memory;
}
uint64_t kvtophys(vm_offset_t a) { return a; }

// ---- the packed files and TrustZone ----------------------------------------
#include "coral_adsp_image.h"
static uint8_t image_copy[sizeof(coral_adsp_image)];
size_t lz4raw_decode_buffer(uint8_t *to,size_t room,const uint8_t *from,size_t bytes,void *work)
{
    size_t out=0,at=0;
    NEED(!work);
    if (fault==BAD_FILE && from!=coral_adsp_image+coral_adsp_files[0].at) return 0;
    while (at<bytes) {
        size_t token=from[at++],n=token>>4;
        if (n==15) do n+=from[at]; while (from[at++]==255);
        NEED(at+n<=bytes && out+n<=room);
        memcpy(to+out,from+at,n);
        out+=n;
        at+=n;
        if (at==bytes) break;
        size_t back=from[at]|(size_t)from[at+1]<<8;
        at+=2;
        n=token&15;
        if (n==15) do n+=from[at]; while (from[at++]==255);
        n+=4;
        NEED(back && back<=out && out+n<=room);
        while (n--) { to[out]=to[out-back]; out++; }
    }
    return out;
}

static int hakios_scm_call(uint64_t f,uint64_t kinds,uint64_t a,uint64_t b,uint64_t c,uint64_t *answer)
{
    NEED(secure_held && a==1);                      // The sensors' processor is 12
    *answer=0;
    switch (f&0xffffff) {
    case 0x201:
        NEED(kinds==SCM_VALUE_AND_BUFFER && !running);
        pas_header++;
        header_known=fault!=HEADER_REFUSED;
        NEED(!memcmp((const void *)b,"\177ELF\1\1",6));
        *answer=!header_known;
        break;
    case 0x202:
        NEED(kinds==SCM_THREE_VALUES && header_known && b==MEMORY && c<=MEMORY_BYTES && c>=0x3000);
        pas_place++;
        place_known=true;
        break;
    case 0x205: {
        NEED(kinds==SCM_ONE_VALUE && place_known && on==off+1 && votes);
        pas_start++;
        // The memory holds what the files hold, with zeroes behind them.
        const uint32_t *row=(const uint32_t *)(const void *)(fw_header+52);
        for (unsigned i=0;i<fw_header[44];i++,row+=8) {
            if (row[0]!=1 || (row[6]>>24&7)==2 || !row[5]) continue;
            for (uint32_t o=0;o<row[5];o++) NEED(memory[row[3]-MEMORY+o]==(o<row[4] ? (uint8_t)(i*7+o/9) : 0));
        }
        if (fault==START_REFUSED) *answer=1;
        else peer_begin();
        break;
    }
    case 0x206:
        pas_stop++;
        running=header_known=place_known=false;
        break;
    default: NEED(!"a call for an image");
    }
    return 0;
}

#pragma clang diagnostic ignored "-Wformat"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#include "coral_audio.c"
static uint32_t volume_said;                                // By iOS, how often
bool hakios_audio_volume(uint32_t *below,bool *muted,uint32_t *generation)
{
    *below=0;
    *muted=false;
    *generation=__atomic_load_n(&volume_said,__ATOMIC_ACQUIRE);
    return *generation!=0;
}

static void go(unsigned steps)
{
    NEED(coral_audio_run(steps));
    UNTIL(!__atomic_load_n(&coral_audio_busy,__ATOMIC_ACQUIRE));
}

int main(int argc,char **argv)
{
    fault=argc>1 ? (unsigned)atoi(argv[1]) : GOOD;
    phone=(struct hakios_board){.ipc={.aoss=AOSS,.ipcc=DOORBELL,.smem=SMEM,.smem_size=SMEM_BYTES,.smem_lock=LOCK},
        .rpmh={.cmd_db=CMD_DB,.cmd_db_size=SIZE,.rsc=RSC,.tcs_offset=0xd00},
        .adsp={.firmware="none",.memory=0x9ab00000,.memory_size=0x01800000}};
    smem_bytes=aligned_alloc(16384,SMEM_BYTES);
    memory=aligned_alloc(16384,MEMORY_BYTES);
    memset(smem_bytes,0,SMEM_BYTES);
    memset(memory,0xa5,MEMORY_BYTES);
    partition(0,OTHER,3);
    if (fault!=NO_PARTITION) partition(1,PARTITION,2);
    mail[QMP_MAGIC/4]=QMP_MAGIC_VALUE;
    mail[QMP_VERSION/4]=1;
    mail[QMP_OUR_BOX/4]=BOX;
    mail[QMP_OUR_BOX_SIZE/4]=0x80;
    mail[QMP_THEIR_LINK/4]=QMP_UP;
    commands=database();
    memcpy(image_copy,coral_adsp_image,sizeof(image_copy));
    static uint8_t other[EDGE];
    memcpy(other,smem_bytes+OTHER,EDGE);

    NEED(!coral_audio_run(12) && !writes);
    if (fault==LOOKS) {
        NEED(coral_audio_sound(2) && !coral_audio_sound(7));
        UNTIL(!__atomic_load_n(&coral_audio_busy,__ATOMIC_ACQUIRE));
        NEED(!sound_level && !writes && said("CORAL SOUND 2 needs the audio DSP"));
        go(1);                                      // Only reads
        NEED(!writes && !pas_header && said("audio-adsp: 1: the DSP's SMP2P item"));
        go(2);
        NEED(!writes && !pas_header && said("the image is whole"));
        go(6);
        NEED(pas_header==1 && !pas_start && !on && !votes);
        go(7);                                      // Started, and off again in order
        NEED(pas_start==1 && pas_stop==1 && !running && on==1 && off==1 && said("THE AUDIO DSP SAYS IT IS UP"));
        NEED(said("ACKNOWLEDGES THE STOP"));
    } else if (fault==GOOD) {                       // By itself, but not before iOS has a speaker
        coral_audio_init();
        usleep(300000);
        NEED(!writes && !pas_header && !sound_level);
        __atomic_store_n(&volume_said,1,__ATOMIC_RELEASE);
        UNTIL(sound_level==4 && !__atomic_load_n(&coral_audio_busy,__ATOMIC_ACQUIRE));
        NEED(said("CORAL SOUND 4 asked for"));
    } else go(11);
    switch (fault) {
    case LOOKS: break;
    case GOOD: case LATE_QUEUE: case OWN_DESCRIPTOR: {
        struct hakios_apr_answer a;
        NEED(running && dsp_started && link_runs && audio_up && votes==1 && on==1 && !off && said("THE AUDIO SERVICES ARE UP"));
        NEED(said("HELLO FROM NODE 5") && said("\"apr_audio_svc\" IS OPEN") && said("CORAL AUDIO 11 of 11 steps, the DSP is on"));
        NEED(cx_vote==9 && xo_vote==3 && said("looked for again after our version")==(fault!=GOOD));
        NEED(coral_dsp_apr(3,0,0,0x1290c,NULL,0,500,&a) && a.opcode==0x1290d && a.words[0]==1);
        // With its rings the link sleeps: ten looks a second for a lost one, and not a thousand
        NEED(said(fault==OWN_DESCRIPTOR ? "NO INTERRUPTS: looks every" : "waits for the processor's rings"));
        usleep(100000);
        unsigned before=shim_blocks;
        usleep(250000);                             // Ten seconds here
        NEED(fault==OWN_DESCRIPTOR ? shim_blocks==before : shim_blocks-before>20 && shim_blocks-before<220);
        go(11);                                     // On already: nothing is asked again
        NEED(said("on already") && pas_start==1 && votes==1);
        NEED(coral_audio_sound(2));
        UNTIL(!__atomic_load_n(&coral_audio_busy,__ATOMIC_ACQUIRE));
        NEED(sound_level==2 && said("CORAL SOUND 2 asked for"));
        coral_audio_busy=true;
        NEED(!coral_audio_run(0));                  // One at a time
        coral_audio_busy=false;
        go(0);
        NEED(!running && !dsp_started && !link_runs && off==1 && sound_downs && said("ACKNOWLEDGES THE STOP"));
        NEED(!coral_dsp_apr(3,0,0,0x1290c,NULL,0,500,&a));
        break;
    }
    case NO_PARTITION: NEED(!writes && !pas_header && said("audio-adsp: step 1: FAILED")); break;
    case BAD_FILE: NEED(!writes && !pas_header && said("DOES NOT UNPACK") && said("step 2: FAILED")); break;
    case MAILBOX_DEAD: NEED(!pas_header && said("DOES NOT ACKNOWLEDGE OUR LINK") && mail[QMP_OUR_LINK/4]==QMP_DOWN); break;
    case HEADER_REFUSED: NEED(pas_header==1 && !pas_place && !pas_start && memory[0]==0xa5 && said("DOES NOT TAKE THE HEADER")); break;
    case LOCK_HELD: NEED(!pas_start && !votes && said("step 6: FAILED")); break;
    case SEQUENCER_BUSY: NEED(!pas_start && !on && !votes && said("is busy") && said("step 7: FAILED")); break;
    case MAILBOX_FULL: NEED(!pas_start && !on && said("DOES NOT TAKE THE MESSAGE") && !mail[BOX/4]); break;
    case START_REFUSED: NEED(pas_start==1 && on==1 && off==1 && !running && !dsp_started && said("DOES NOT START THE AUDIO DSP")); break;
    case SILENT: NEED(pas_start==1 && pas_stop==1 && !running && said("NOT A WORD FROM THE AUDIO DSP")); break;
    case CRASHES: NEED(pas_stop==1 && !running && said("LAST WORDS (item 423, 64 bytes): \"err_qdi.c:1054:EF:audio\"")); break;
    case SERVICES_DOWN: NEED(pas_stop==1 && !running && !link_runs && said("DO NOT SAY THEY ARE UP")); break;
    case NO_STOP_ACK:
        NEED(running && dsp_started);
        go(0);
        NEED(!running && pas_stop==1 && said("DOES NOT ACKNOWLEDGE THE STOP"));
        go(11);
        NEED(pas_start==1 && said("NOT STARTED AGAIN"));
        break;
    }
    NEED(cx_vote==0 || cx_vote==9);                // Never lowered: the display lives on it as well
    NEED(!memcmp(other,smem_bytes+OTHER,EDGE));     // The sensors' partition
    NEED(!memcmp(image_copy,coral_adsp_image,sizeof(image_copy)) && canary_whole());
    PASS("ADSP PASS %d\n",(int)fault);
}
