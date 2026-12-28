// SPDX-License-Identifier: MIT
// Read-only group cache. Metadata, replacement and buffer exchanges are
// serialized by the existing disk mutex. Slabs are allocated outside it.
#pragma once
enum { DSU_WAYS=8, DSU_SETS=2048, DSU_SLAB_LINES=32,
       DSU_SLAB_BYTES=DSU_SLAB_LINES*DSU_CHUNK,
       DSU_SLABS=DSU_SETS*DSU_WAYS/DSU_SLAB_LINES };
_Static_assert((uint64_t)DSU_SLAB_BYTES*DSU_SLABS==(1ULL<<30),"one GiB");
static struct dsu_line dsu_ways[DSU_SETS][DSU_WAYS];
static bool dsu_wide;

// Quiescent transitions only. Rebuild all pointers before releasing any
// slabs, including those exchanged with the small cache.
static void dsu_select_cache(uint8_t *const *slabs)
{
    dsu_wide=false;
    dsu_cache_init();
    memset(dsu_ways,0,sizeof(dsu_ways));
    if (!slabs) return;
    for (unsigned i=0;i<DSU_SETS*DSU_WAYS;i++) {
        dsu_ways[i/DSU_WAYS][i%DSU_WAYS].bytes=
            slabs[i/DSU_SLAB_LINES]+(i%DSU_SLAB_LINES)*DSU_CHUNK;
    }
    dsu_wide=true;
}

static inline void dsu_mru(struct dsu_line *set,unsigned way,struct dsu_line entry)
{
    for (;way;way--) set[way]=set[way-1];
    set[0]=entry;
}

static inline uint8_t *dsu_wide_hit(unsigned g,bool consume)
{
    if (!dsu_wide) return NULL;
    struct dsu_line *set=dsu_ways[g%DSU_SETS];
    for (unsigned i=0;i<DSU_WAYS;i++) {
        if (set[i].tag!=g+1) continue;
        struct dsu_line hit=set[i];
        if (consume && i) dsu_mru(set,i,hit);
        return hit.bytes;
    }
    return NULL;
}

static inline bool dsu_in_use(unsigned tag,unsigned g,size_t remaining)
{
    if (!tag) return false;
    if (tag>g && (uint64_t)(tag-g-1)*DSU_CHUNK<remaining) return true;
    for (unsigned i=0;i<CORAL_QMAX;i++) {
        unsigned h=__atomic_load_n(&dsu_pending[i],__ATOMIC_RELAXED);
        if (h && tag-(h&DSU_HINT_TAG)<dsu_hint_count(h)) return true;
    }
    return false;
}

// A staging entry is eligible only after all digests in its batch pass.
// If all eight victims are pinned the original direct slot stays valid.
static inline uint8_t *dsu_promote(unsigned g,size_t remaining)
{
    struct dsu_line *line=&dsu_cache[g%DSU_LINES];
    if (line->tag!=g+1) return NULL;
    uint8_t *bytes=line->bytes;
    if (!dsu_wide) return bytes;
    struct dsu_line *set=dsu_ways[g%DSU_SETS];
    for (unsigned i=DSU_WAYS;i>0;i--) {
        struct dsu_line old=set[i-1];
        if (dsu_in_use(old.tag,g,remaining)) continue;
        dsu_mru(set,i-1,*line);
        *line=(struct dsu_line){0,old.bytes};
        break;
    }
    return bytes;
}
