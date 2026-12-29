// SPDX-License-Identifier: APSL-2.0
// Included by coral_startup.h. The sensor processor (SLPI) of the Pixel 4 XL,
// step 1: look, change nothing. Light, proximity, motion, compass and pressure
// hang on a bus of its own, so iOS gets none of them until it runs. It needs
// its signed firmware, a start by TrustZone, SMP2P and GLINK in the shared
// memory, and its settings served as files. Every fact below is from the
// factory device tree. Boot argument coral_slpi=0 leaves even the look out.
#pragma once
#include <vm/memory_types.h>
#include "smem.h"
#include "smp2p.h"

enum {
    SLPI_SMEM=0x86000000, SLPI_SMEM_BYTES=0x200000, SLPI_AOP=0x0c300000,
    SLPI_HOST=3, SLPI_PAS=12,                       // In the shared memory, and to TrustZone
    SLPI_THEIRS=481, SLPI_OURS=430, SLPI_WORDS=424, // SMP2P each way, and why it stopped
};
static struct hakios_smem slpi_smem;

static void slpi_items(const char *who,uint16_t one,uint16_t other)
{
    static struct smem_item found[96];
    uint32_t line_size=0,size=0,at=hakios_smem_partition(&slpi_smem,one,other,&line_size,&size);
    if (!at) { printf("CORAL SLPI no memory shared by %s\n",who); return; }
    unsigned count=hakios_smem_items(&slpi_smem,at,line_size,found,96);
    printf("CORAL SLPI %s: %#x bytes at %#x, %u items\n",who,size,SLPI_SMEM+at,count);
    for (unsigned i=0;i<count && i<96;) {
        char text[160];
        int n=0;
        for (unsigned k=0;k<8 && i<count && i<96;k++,i++)
            n+=scnprintf(text+n,sizeof(text)-(size_t)n," %u:%u",found[i].item,found[i].size);
        printf("CORAL SLPI   item:bytes%s\n",text);
    }
}

static void slpi_smp2p(const char *who,uint32_t item)
{
    struct smp2p p;
    uint32_t size=0,at=hakios_smem_item(&slpi_smem,0,SLPI_HOST,item,&size);
    if (!at) { printf("CORAL SLPI %s (item %u) not there\n",who,item); return; }
    if (size<sizeof(p) || !hakios_smem_peek(&slpi_smem,at,&p,sizeof(p))) {
        printf("CORAL SLPI %s (item %u) has %u bytes\n",who,item,size);
        return;
    }
    printf("CORAL SLPI %s: magic %#x version %#x from %u to %u, %u of %u entries, flags %#x\n",who,p.magic,p.version,
           p.local,p.remote,p.valid,p.total,p.flags);
    for (unsigned i=0;p.magic==SMP2P_MAGIC && i<p.valid && i<16;i++) {
        char name[17];
        for (unsigned k=0;k<16;k++) name[k]=p.entry[i].name[k]>32 && p.entry[i].name[k]<127 ? p.entry[i].name[k] : 0;
        name[16]=0;
        printf("CORAL SLPI   %s = %#x\n",name,p.entry[i].value);
    }
}

static void slpi_worker(__unused void *arg,__unused wait_result_t r)
{
    // After the disk, touch and the clocks have made their firmware calls.
    while (!coral_lmh_ready() && panel_now()<90000000000ull) delay_for_interval(500,NSEC_PER_MSEC);
    delay_for_interval(5,NSEC_PER_SEC);
    vm_offset_t smem=ml_io_map_unmappable(SLPI_SMEM,SLPI_SMEM_BYTES,VM_WIMG_WCOMB),aop=ml_io_map(SLPI_AOP,0x1000);
    if (!smem || !aop) { printf("CORAL SLPI no room to look\n"); thread_terminate(current_thread()); return; }
    slpi_smem=(struct hakios_smem){(const volatile uint8_t *)smem,SLPI_SMEM_BYTES};

    struct smem_table t={0};
    bool table=hakios_smem_peek(&slpi_smem,SLPI_SMEM_BYTES-SMEM_TABLE_SIZE,&t,sizeof(t)) && !memcmp(t.magic,"$TOC",4);
    printf("CORAL SLPI shared memory table %s, version %u, %u partitions\n",table ? "found" : "MISSING",t.version,t.count);
    if (table) {
        slpi_items("everyone",SMEM_GLOBAL,SMEM_GLOBAL);
        slpi_items("us and the sensor processor",0,SLPI_HOST);
        slpi_smp2p("its state",SLPI_THEIRS);
        slpi_smp2p("our state",SLPI_OURS);
        char why[81]={0};
        uint32_t size=0,at=hakios_smem_item(&slpi_smem,0,SLPI_HOST,SLPI_WORDS,&size);
        if (at) (void)hakios_smem_peek(&slpi_smem,at,why,size<80 ? size : 80);
        for (unsigned i=0;i<80 && why[i];i++) if (why[i]<32 || why[i]>126) why[i]='?';
        printf("CORAL SLPI last words: %s\n",at ? why[0] ? why : "(empty)" : "(no item)");
    }
    // The always-on processor's mailbox, which is told when a processor starts.
    uint32_t m[15];
    for (unsigned i=0;i<15;i++) m[i]=link_get(aop+4*i);
    printf("CORAL SLPI AOP mailbox %#x v%u: its link %#x/%#x channel %#x/%#x box %#x+%#x, ours %#x/%#x %#x/%#x box %#x+%#x\n",
           m[0],m[1],m[3],m[4],m[5],m[6],m[8],m[7],m[9],m[10],m[11],m[12],m[14],m[13]);
    // Whether TrustZone knows an image, in both calling conventions. The GPU's
    // (13) was accepted at the start, so it shows what a yes looks like.
    static const struct { unsigned id; const char *name; } images[]={{1,"audio"},{4,"modem"},{SLPI_PAS,"sensors"},{13,"GPU"},{18,"compute"},{63,"none"}};
    for (unsigned i=0;i<sizeof(images)/sizeof(*images);i++) {
        uint64_t wide=0,narrow=0;
        int a=coral_lmh_transport.invoke(0x42000207,1,images[i].id,0,0,0,&wide),b=coral_lmh_transport.invoke(0x02000207,1,images[i].id,0,0,0,&narrow);
        printf("CORAL SLPI TrustZone on image %u (%s): 64 bit status %d answer %llu, 32 bit status %d answer %llu\n",images[i].id,
               images[i].name,a,wide,b,narrow);
    }
    ml_io_unmap(smem,SLPI_SMEM_BYTES);
    thread_terminate(current_thread());
}

static void coral_slpi_start(void)
{
    uint32_t on=1;
    thread_t t;
    (void)PE_parse_boot_argn("coral_slpi",&on,sizeof(on));
    if (on && kernel_thread_start(slpi_worker,NULL,&t)==KERN_SUCCESS) thread_deallocate(t);
}
