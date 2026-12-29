// SPDX-License-Identifier: APSL-2.0
// Shared by XNU and the host controller model. Included after the DSU map.
#pragma once
#include "coral_cache_probe.h"
// The 64 direct slots also stage validated batches for the optional wide
// cache. Give a promoted slot an unused or evicted buffer in exchange.
// No extra 64 KiB copy, no DMA pointers and no shared buffer ownership.
#define DSU_LINES 64u
struct dsu_line { unsigned tag; uint8_t *bytes; };
static struct dsu_line dsu_cache[DSU_LINES];
static uint8_t dsu_small[DSU_LINES][DSU_CHUNK];
static void dsu_cache_init(void)
{
    for (unsigned i=0;i<DSU_LINES;i++) dsu_cache[i]=(struct dsu_line){0,dsu_small[i]};
}
static struct coral_cache_probe dsu_probe;
_Static_assert(DSU_PAGES/DSU_GROUP==CORAL_GROUPS && DSU_LINES==CORAL_REAL_LINES &&
               DSU_CHUNK==65536,"probe geometry");

// Keep one timed implementation for both the single and queued paths.
static __attribute__((noinline)) bool dsu_matches(unsigned group,struct dsu_line *line)
{
    uint64_t check_start=coral_ticks();
    bool match=coral_group_digest(&dsu_digest,coral_sha2_mask(),line->bytes,DSU_CHUNK,
                                  coral_hashes[group],dsu_hash,coral_arm_digest);
    if (dsu_available) dsu_stats.verify+=coral_ticks()-check_start;
    return match;
}

#ifdef CORAL_REWRITE
// The only change to verified bytes. Both fill paths call this after the
// digest and before the tag, so neither cache can hold the original code.
// Enabled once, after the comparisons that need the bytes of the flash.
static bool dsu_rewriting;
static uint64_t dsu_rewrite_ticks,dsu_rewrite_words;
static unsigned dsu_rewrite_groups;
static __attribute__((noinline)) void dsu_rewrite(unsigned group,struct dsu_line *line)
{
    if (!dsu_rewriting) return;
    uint64_t start=coral_ticks();
    unsigned words=coral_rewrite_group(&dsu_rewrite_table,group,line->bytes);
    // One writer under the storage mutex. The display only loads these.
    if (words) __atomic_store_n(&dsu_rewrite_groups,dsu_rewrite_groups+1,__ATOMIC_RELAXED);
    __atomic_store_n(&dsu_rewrite_words,dsu_rewrite_words+words,__ATOMIC_RELAXED);
    __atomic_store_n(&dsu_rewrite_ticks,dsu_rewrite_ticks+coral_ticks()-start,__ATOMIC_RELAXED);
}
#else
#define dsu_rewrite(group,line) ((void)0)
#endif

static unsigned dsu_fill(unsigned group,struct dsu_line *line)
{
    if (group>=DSU_PAGES/DSU_GROUP) return 30;
    line->tag=0;
    for (unsigned i=0;i<DSU_GROUP;) {
        uint32_t page=0;
        unsigned n=dsu_run(&port.map,group*DSU_GROUP+i,DSU_GROUP-i,&page);
        if (!n || page>=DSU_DATA_PAGES || n>DSU_DATA_PAGES-page) return 31;
        struct dsu_location r={port.report.data_first+page,n};
        if (r.lba<port.report.data_first || r.lba+n-1>port.report.data_last) return 32;
        unsigned rc=coral_transfer(&port,2,line->bytes+i*DSU_PAGE,&r);
        if (rc) return rc;
        i+=n;
    }
    if (!dsu_matches(group,line)) {
        memset(line->bytes,0,DSU_CHUNK);
        return 33;
    }
    dsu_rewrite(group,line);
    ++port.report.verified;
    line->tag=group+1;
    if (port.measure) coral_cache_fill(&dsu_probe,group,false);
    return 0;
}

// A waiter publishes its range as one word before taking the disk mutex.
// Bits 0..20 hold the first group plus one. Bits 21..23 hold count minus
// one. Bits 24..31 record each group already served. APFS file reads are
// at most 128 KiB (three groups if unaligned). Larger requests publish
// only the first eight groups. No caller pointer or user data is shared.
static unsigned dsu_pending[CORAL_QMAX];
#define DSU_HINT_TAG ((1u<<21)-1)
#define DSU_HINT_MAX 8u
#define DSU_HANDLED (1u<<24)
_Static_assert(DSU_PAGES/DSU_GROUP<=DSU_HINT_TAG,"hint group");
_Static_assert(DSU_LINES==64,"one cache reservation per bit");
static unsigned dsu_depth=1;
static uint64_t dsu_bench_report;
static unsigned dsu_batch_peak,dsu_extra_groups;

static unsigned dsu_hint_count(unsigned word)
{
    return 1+((word>>21)&(DSU_HINT_MAX-1));
}

static unsigned dsu_join(uint64_t off,size_t len)
{
    const uint64_t disk=(uint64_t)DSU_PAGES*DSU_PAGE;
    if (!len || off>=disk || len>disk-off) return CORAL_QMAX;
    unsigned first=(unsigned)(off/DSU_CHUNK);
    unsigned span=(unsigned)((off+len-1)/DSU_CHUNK)-first+1;
    if (span>DSU_HINT_MAX) span=DSU_HINT_MAX;
    unsigned hint=(first+1)|((span-1)<<21);
    for (unsigned i=0; i<CORAL_QMAX; ++i) {
        unsigned empty=0;
        if (__atomic_compare_exchange_n(&dsu_pending[i],&empty,hint,false,
                                        __ATOMIC_RELAXED,__ATOMIC_RELAXED)) return i;
    }
    return CORAL_QMAX;
}

static void dsu_leave(unsigned i)
{
    if (i<CORAL_QMAX) __atomic_store_n(&dsu_pending[i],0,__ATOMIC_RELAXED);
}

#include "coral_dsu_wide.h"

// Never fetch unrelated data to fill slots. A request spanning a fragmented
// group stays on the original extent walker. A collision stays serialized.
static __attribute__((noinline)) unsigned dsu_demand(unsigned group,size_t remaining)
{
    unsigned groups[CORAL_QMAX],n=0;
    struct dsu_location range;
    struct dsu_line *first=&dsu_cache[group%DSU_LINES];
    if (dsu_depth<2 || !dsu_group_range(&port,group,&range)) return dsu_fill(group,first);
    groups[n++]=group;
    uint64_t mask=1ULL<<(group%DSU_LINES);
    // Reserve the caller's entire next cache window, including groups
    // already present. A waiter must not evict a hit we are about to copy.
    for (unsigned j=1; j<DSU_LINES && n<dsu_depth && (size_t)j*DSU_CHUNK<remaining; ++j) {
        unsigned g=group+j;
        uint64_t bit=1ULL<<(g%DSU_LINES);
        mask|=bit;
        if (dsu_cache[g%DSU_LINES].tag==g+1 || dsu_wide_hit(g,false) ||
            !dsu_group_range(&port,g,&range)) continue;
        groups[n++]=g;
    }
    // Reserve every waiting hit before selecting misses. Slot order
    // must not decide whether one waiter's hit can be evicted by another.
    // A waiter cannot clear its slot until it acquires this mutex. New
    // waiters that join after this snapshot wait for the next batch.
    unsigned hints[CORAL_QMAX],span=0,own=n;
    if (n<dsu_depth) for (unsigned i=0;i<CORAL_QMAX;++i) {
        unsigned word=__atomic_load_n(&dsu_pending[i],__ATOMIC_RELAXED);
        hints[i]=word;
        if (!word) continue;
        unsigned tag=word&DSU_HINT_TAG, count=dsu_hint_count(word);
        if (count>span) span=count;
        for (unsigned k=0;k<count;k++) {
            unsigned index=(tag+k-1)%DSU_LINES;
            if (dsu_cache[index].tag==tag+k) {
                mask|=1ULL<<index;
                hints[i]|=DSU_HANDLED<<k;
            } else if (dsu_wide_hit(tag+k-1,false)) hints[i]|=DSU_HANDLED<<k;
        }
        if (word!=hints[i]) __atomic_store_n(&dsu_pending[i],hints[i],__ATOMIC_RELAXED);
    }
    // Give each waiter its first group before considering second groups.
    // A busy or fragmented line stays with the original synchronous path.
    for (unsigned k=0;k<span && n<dsu_depth;k++) {
        unsigned handled=DSU_HANDLED<<k;
        for (unsigned i=0;i<CORAL_QMAX && n<dsu_depth;i++) {
            unsigned word=hints[i];
            if (!word || (word&handled) || k>=dsu_hint_count(word)) continue;
            unsigned g=(word&DSU_HINT_TAG)-1+k;
            uint64_t bit=1ULL<<(g%DSU_LINES);
            if (mask&bit) {
                unsigned j=0;
                while (j<n && groups[j]!=g) j++;
                if (j==n) continue;
            } else {
                if (!dsu_group_range(&port,g,&range)) continue;
                mask|=bit;
                groups[n++]=g;
            }
            hints[i]|=handled;
            __atomic_store_n(&dsu_pending[i],hints[i],__ATOMIC_RELAXED);
        }
    }
    if (n==1) return dsu_fill(group,first);
    unsigned rc=coral_queue_read(&port,groups,n);
    if (rc) return rc;
    // Invalidate before copying. No tags go live until every digest agrees.
    for (unsigned i=0;i<n;++i) {
        struct dsu_line *line=&dsu_cache[groups[i]%DSU_LINES];
        line->tag=0;
        memcpy(line->bytes,coral_batch_data(&port,i),DSU_CHUNK);
        if (!dsu_matches(groups[i],line)) {
            for (unsigned j=0;j<=i;++j) memset(dsu_cache[groups[j]%DSU_LINES].bytes,0,DSU_CHUNK);
            return 33;
        }
    }
    for (unsigned i=0;i<n;++i) {
        struct dsu_line *line=&dsu_cache[groups[i]%DSU_LINES];
        dsu_rewrite(groups[i],line);
        line->tag=groups[i]+1;
    }
    if (port.measure)
        for (unsigned i=0;i<n;++i) coral_cache_fill(&dsu_probe,groups[i],i>=own);
    port.report.verified+=n;
    if (n>dsu_batch_peak) dsu_batch_peak=n;
    dsu_extra_groups+=n-1;
    return 0;
}

// Compare the same 31 digest-checked groups at depths 1, 4 and 31.
// Reverse sweep order on the second set. Exclude the byte comparison
// from transfer time. Timings are in microseconds per 64 KiB group.
static unsigned dsu_queue_check(void)
{
    const unsigned depths[]={1,4,CORAL_QMAX};
    uint64_t times[3]={0};
    unsigned groups[CORAL_QMAX];
    dsu_depth=1;
    for (unsigned pass=0;pass<2;++pass) {
        for (unsigned i=0;i<CORAL_QMAX;++i) {
            groups[i]=(pass ? 142000u : 34567u)+i;
            struct dsu_location r;
            if (!dsu_group_range(&port,groups[i],&r)) return 0;
            unsigned rc=dsu_fill(groups[i],&dsu_cache[i]);
            if (rc) return rc;
            // Reference data is not a demand cache entry.
            dsu_cache[i].tag=0;
        }
        for (unsigned lap=0;lap<3;++lap) {
            unsigned k=pass ? 2-lap : lap;
            for (unsigned i=0;i<CORAL_QMAX;) {
                unsigned n=CORAL_QMAX-i;
                if (n>depths[k]) n=depths[k];
                uint64_t begin=coral_ticks();
                unsigned rc=coral_queue_read(&port,groups+i,n);
                times[k]+=coral_ticks()-begin;
                if (rc) return rc;
                for (unsigned j=0;j<n;++j) {
                    memcpy(dsu_sector,coral_batch_data(&port,j),DSU_CHUNK);
                    if (memcmp(dsu_sector,dsu_cache[i+j].bytes,DSU_CHUNK)) return 42;
                }
                i+=n;
            }
        }
    }
    uint64_t report=0;
    unsigned best=0;
    for (unsigned i=0;i<3;++i) {
        uint64_t us=(times[i]*10+96*2*CORAL_QMAX)/(192*2*CORAL_QMAX);
        if (!us || us>65535) return 0;
        report|=us<<(16*i);
        if (times[i]*10<times[best]*9) best=i;
    }
    dsu_depth=depths[best];
    __atomic_store_n(&dsu_bench_report,report|((uint64_t)dsu_depth<<48),__ATOMIC_RELEASE);
    return 0;
}
