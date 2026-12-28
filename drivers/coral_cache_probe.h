// SPDX-License-Identifier: MIT
// Statistics for the fixed 24B156 disk. Only the storage mutex owner
// touches tags and the bitmap. The panel can read independent aggregate
// counters with the writer stopped. No controller or cache decisions here.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
    CORAL_GROUPS=236000, CORAL_REAL_LINES=64,
    CORAL_SHADOW_WAYS=8, CORAL_SHADOW_SIZES=8,
    CORAL_WAIT_BINS=24
};

struct coral_cache_sample {
    unsigned unique,repeats,hinted,used;
    unsigned lookups,direct,fills[CORAL_SHADOW_SIZES];
    unsigned requests[2],p95[2],p99[2];
    uint64_t bytes,cleared,clear_ticks;
};

struct coral_cache_probe {
    // Direct 4 MiB control plus eight-way sets at 4, 16, 32, 64, 128,
    // 256, 512 and 1024 MiB. The first set holds the MRU tag at index 0.
    unsigned direct[CORAL_REAL_LINES];
    unsigned sets[8+32+64+128+256+512+1024+2048][CORAL_SHADOW_WAYS];
    uint8_t seen[(CORAL_GROUPS+7)/8];
    uint64_t pending;
    struct coral_cache_sample stats;
    unsigned histogram[2][CORAL_WAIT_BINS];
};
_Static_assert(sizeof(struct coral_cache_probe)<160*1024,"bounded shadow probes");

// One writer, relaxed readers. Saturate even during a multi-day run.
static inline void coral_cache_inc(unsigned *p)
{
    unsigned n=__atomic_load_n(p,__ATOMIC_RELAXED);
    if (n!=UINT32_MAX) __atomic_store_n(p,n+1,__ATOMIC_RELAXED);
}

// Mark a fill only after successful validation of the complete batch.
// An unconsumed hint expires when its direct-mapped line is replaced.
static inline void coral_cache_fill(struct coral_cache_probe *c,unsigned g,bool hint)
{
    if (g>=CORAL_GROUPS) return;
    uint8_t bit=(uint8_t)(1u<<(g%8));
    coral_cache_inc((c->seen[g/8]&bit) ? &c->stats.repeats : &c->stats.unique);
    c->seen[g/8]|=bit;
    uint64_t mask=1ULL<<(g%CORAL_REAL_LINES);
    if (hint) {
        c->pending|=mask;
        coral_cache_inc(&c->stats.hinted);
    } else c->pending&=~mask;
}

// Replay only data copied to callers, once per logical group in a read.
// The simulated caches start cold and neither issue nor predict hints.
static inline void coral_cache_use(struct coral_cache_probe *c,unsigned g)
{
    if (g>=CORAL_GROUPS) return;
    unsigned slot=g%CORAL_REAL_LINES,tag=g+1;
    uint64_t mask=1ULL<<slot;
    if (c->pending&mask) {
        c->pending&=~mask;
        coral_cache_inc(&c->stats.used);
    }
    coral_cache_inc(&c->stats.lookups);
    if (c->direct[slot]!=tag) {
        c->direct[slot]=tag;
        coral_cache_inc(&c->stats.direct);
    }
    unsigned base=0;
    for (unsigned i=0;i<CORAL_SHADOW_SIZES;i++) {
        unsigned n=i ? 16u<<i : 8u;
        unsigned *set=c->sets[base+(g&(n-1))];
        base+=n;
        if (set[0]==tag) continue;
        unsigned way=1;
        while (way<CORAL_SHADOW_WAYS && set[way]!=tag) way++;
        if (way==CORAL_SHADOW_WAYS) {
            coral_cache_inc(&c->stats.fills[i]);
            way--;
        }
        while (way) { set[way]=set[way-1]; way--; }
        set[0]=tag;
    }
}

// Upper bounds in powers of two microseconds. The last bin is open.
// The timebase is 19.2 MHz. Include the uncontended lock instructions.
static inline unsigned coral_wait_bin(uint64_t ticks)
{
    if (ticks<=19) return 0;
    if (ticks>((1ULL<<(CORAL_WAIT_BINS-2))*96)/5) return CORAL_WAIT_BINS-1;
    return 32u-(unsigned)__builtin_clz((unsigned)((ticks*5-1)/96));
}

static inline void coral_cache_request(struct coral_cache_probe *c,bool miss,uint64_t ticks,
                                        uint64_t bytes,uint64_t cleared,uint64_t clear_ticks)
{
    if (!bytes) return;
    coral_cache_inc(&c->histogram[miss][coral_wait_bin(ticks)]);
    uint64_t total=__atomic_load_n(&c->stats.bytes,__ATOMIC_RELAXED);
    __atomic_store_n(&c->stats.bytes,total+bytes,__ATOMIC_RELAXED);
    __atomic_store_n(&c->stats.cleared,cleared,__ATOMIC_RELAXED);
    __atomic_store_n(&c->stats.clear_ticks,clear_ticks,__ATOMIC_RELAXED);
}

// Percentiles are computed only on the slow display sampler, never in
// the read loop. 0 means no sample, UINT32_MAX means beyond the last bound.
static inline void coral_cache_snapshot(const struct coral_cache_probe *c,struct coral_cache_sample *s)
{
#define CORAL_SAMPLE(k) s->k=__atomic_load_n(&c->stats.k,__ATOMIC_RELAXED)
    CORAL_SAMPLE(unique); CORAL_SAMPLE(repeats); CORAL_SAMPLE(hinted); CORAL_SAMPLE(used);
    CORAL_SAMPLE(lookups); CORAL_SAMPLE(direct); CORAL_SAMPLE(bytes);
    CORAL_SAMPLE(cleared); CORAL_SAMPLE(clear_ticks);
    for (unsigned i=0;i<CORAL_SHADOW_SIZES;i++) CORAL_SAMPLE(fills[i]);
#undef CORAL_SAMPLE
    for (unsigned type=0;type<2;type++) {
        unsigned bins[CORAL_WAIT_BINS];
        uint64_t total=0,at=0;
        for (unsigned i=0;i<CORAL_WAIT_BINS;i++) {
            bins[i]=__atomic_load_n(&c->histogram[type][i],__ATOMIC_RELAXED);
            total+=bins[i];
        }
        s->requests[type]=total>UINT32_MAX ? UINT32_MAX : (unsigned)total;
        s->p95[type]=s->p99[type]=0;
        for (unsigned i=0;total && i<CORAL_WAIT_BINS;i++) {
            at+=bins[i];
            unsigned bound=i==CORAL_WAIT_BINS-1 ? UINT32_MAX : 1u<<i;
            if (at*100>=total*95 && !s->p95[type]) s->p95[type]=bound;
            if (at*100>=total*99) { s->p99[type]=bound; break; }
        }
    }
}

// Use K for 1000 us, rounding bounds up. LONG is the open bin.
static inline void coral_wait_label(char out[8],unsigned bound)
{
    if (bound==UINT32_MAX) snprintf(out,8,"LONG");
    else if (!bound) snprintf(out,8,"--");
    else if (bound>9999) snprintf(out,8,"%uK",1+(bound-1)/1000);
    else snprintf(out,8,"%u",bound);
}
