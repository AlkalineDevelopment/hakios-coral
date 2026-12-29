// SPDX-License-Identifier: MIT
// Compare the live tree with Google's SM8150 v2 graphics nodes before the
// survey touches a register. Linked only into the survey, so the walk below
// costs nothing on a normal boot. Metadata only.
#include "gpu.h"
#include <string.h>
#include <libfdt.h>

static bool words(const void *tree, int node, const char *key, const uint32_t *v, int count)
{
    int len;
    if (node < 0) return false;
    const fdt32_t *p = fdt_getprop(tree, node, key, &len);
    if (!p || len != count*4) return false;
    for (int i=0; i<count; ++i) if (fdt32_ld(p+i) != v[i]) return false;
    return true;
}
#define WORDS(node,key,...) words(fdt,node,key,(const uint32_t[]){__VA_ARGS__}, \
                                 sizeof((const uint32_t[]){__VA_ARGS__})/4)

static bool is(const void *tree, int node, const char *key, const char *s)
{
    int len;
    if (node < 0) return false;
    const char *p = fdt_getprop(tree, node, key, &len);
    return p && len == (int)strlen(s)+1 && !memcmp(p, s, len);
}

static bool on(const void *tree, int node)
{
    return node >= 0 && (!fdt_getprop(tree,node,"status",NULL) ||
           is(tree,node,"status","ok") || is(tree,node,"status","okay"));
}

static bool compatible(const void *tree, int node, const char *s)
{
    return node >= 0 && !fdt_node_check_compatible(tree,node,s);
}

static int child_of(const void *tree, int parent, const char *unit)
{
    return parent < 0 ? -1 : fdt_subnode_offset(tree,parent,unit);
}

struct graphics {
    int core, gmu, smmu, iommu, hyp, clock, cx, gx, hw;
};

// One pass over /soc. Repeated lookups are slow with the caches off.
static bool locate(const void *fdt, int soc, struct graphics *n)
{
    memset(n,0xff,sizeof(*n));
    int node;
    fdt_for_each_subnode(node,fdt,soc) {
        int len;
        const char *s=fdt_get_name(fdt,node,&len);
        if (!s) return false;
#define FIND(member,unit) \
        if (len==(int)sizeof(unit)-1 && !memcmp(s,unit,sizeof(unit)-1)) { \
            if (n->member>=0) return false; \
            n->member=node; \
            continue; \
        }
        FIND(core,"qcom,kgsl-3d0@2C00000")
        FIND(gmu,"qcom,gmu@0x2C6A000")
        FIND(smmu,"kgsl-smmu@0x02ca0000")
        FIND(iommu,"qcom,kgsl-iommu@0x02CA0000")
        FIND(hyp,"qcom,kgsl-hyp")
        FIND(clock,"qcom,gpucc")
        FIND(cx,"qcom,gdsc@0x2c9106c")
        FIND(gx,"qcom,gdsc@0x2c9100c")
        FIND(hw,"syscon@0x2c91540")
#undef FIND
    }
    return node == -FDT_ERR_NOTFOUND;
}

static bool core(const void *fdt, int node)
{
    return compatible(fdt,node,"qcom,kgsl-3d0") && on(fdt,node) &&
           WORDS(node,"reg",0x02c00000,0x40000,0x02c61000,0x800,0x06900000,0x44000,0x00780000,0x6fff) &&
           WORDS(node,"interrupts",0,300,0) && WORDS(node,"qcom,chipid",CORAL_GPU_CHIPID) &&
           WORDS(node,"qcom,highest-bank-bit",15) && WORDS(node,"qcom,ubwc-mode",3) &&
           WORDS(node,"qcom,gpu-speed-bin",0x4130,0xe0000000,29);
}

// The HFI table is built from these rows, highest first, then off.
static bool levels(const void *fdt, int node)
{
    static const uint32_t rows[]={675000000,585000000,499200000,427000000,345000000,257000000,0};
    int bins=child_of(fdt,node,"qcom,gpu-pwrlevel-bins");
    for (unsigned bin=0;bin<2;bin++) {
        char table[]="qcom,gpu-pwrlevels-0";
        table[sizeof(table)-2]=(char)('0'+bin);
        int t=child_of(fdt,bins,table);
        const uint32_t *khz=rows+!bin;
        unsigned count=7-!bin;
        if (!WORDS(t,"qcom,speed-bin",bin)) return false;
        for (unsigned i=0;i<count;i++) {
            char name[]="qcom,gpu-pwrlevel@0";
            name[sizeof(name)-2]=(char)('0'+i);
            if (!WORDS(child_of(fdt,t,name),"qcom,gpu-freq",khz[i])) return false;
        }
    }
    return true;
}

static bool streams(const void *fdt, const struct graphics *n)
{
    uint32_t ph=n->smmu<0 ? 0 : fdt_get_phandle(fdt,n->smmu);
    return ph && ph!=UINT32_MAX && WORDS(n->smmu,"#iommu-cells",2) &&
           WORDS(child_of(fdt,n->iommu,"gfx3d_user"),"iommus",ph,0,0x401) &&
           WORDS(child_of(fdt,n->iommu,"gfx3d_secure"),"iommus",ph,2,0x400) &&
           WORDS(child_of(fdt,n->gmu,"gmu_user"),"iommus",ph,4,0x400) &&
           WORDS(child_of(fdt,n->gmu,"gmu_kernel"),"iommus",ph,5,0x400);
}

static uint64_t read64(const fdt32_t *p)
{
    return ((uint64_t)fdt32_ld(p) << 32) | fdt32_ld(p + 1);
}

static bool hits(uint64_t start, uint64_t bytes)
{
    if (!bytes || start > UINT64_MAX-bytes) return true;
    for (unsigned i=0;i<sizeof(coral_gpu_pool)/sizeof(*coral_gpu_pool);i++)
        if (start<coral_gpu_pool[i].end && coral_gpu_pool[i].start<start+bytes) return true;
    return start<coral_gpu_private.end && coral_gpu_private.start<start+bytes;
}

// The secure image region by content, so a renamed or moved node is a
// mismatch and not a silent fallback. Everything else must miss our ranges.
static bool regions(const void *fdt, int rm, bool *zap)
{
    int node;
    unsigned found=0;
    bool clear=rm>=0;
    *zap=false;
    fdt_for_each_subnode(node,fdt,rm) {
        int n,len;
        const char *s=fdt_get_name(fdt,node,&len);
        const fdt32_t *reg=fdt_getprop(fdt,node,"reg",&n);
        if (!s) return false;
        if (len>=14 && !memcmp(s,"pil_gpu_region",14) && (len==14 || s[14]=='@')) {
            ++found;
            *zap=fdt_getprop(fdt,node,"no-map",NULL) &&
                 WORDS(node,"reg",0,(uint32_t)CORAL_GPU_ZAP,0,(uint32_t)CORAL_GPU_ZAP_BYTES);
        }
        // inspect() already recognized the eight requests with no address.
        // Nothing here places them. A driver that does must share this list.
        if (!reg) continue;
        if (n<=0 || n%16) return false;
        for (int i=0;i<n/4;i+=4) if (hits(read64(reg+i),read64(reg+i+2))) clear=false;
    }
    if (found!=1) *zap=false;
    if (node != -FDT_ERR_NOTFOUND) return false;
    int count=fdt_num_mem_rsv(fdt);
    if (count<0) return false;
    for (int i=0;i<count;i++) {
        uint64_t a,bytes;
        if (fdt_get_mem_rsv(fdt,i,&a,&bytes) || hits(a,bytes)) return false;
    }
    return clear;
}

void gpu_nodes(const void *fdt, const struct report *map, struct gpu_nodes *out)
{
    struct graphics n;
    *out=(struct gpu_nodes){.failed=GPU_POOL*2-1};
    int soc=fdt_path_offset(fdt,"/soc"),rm=fdt_path_offset(fdt,"/reserved-memory");
    if (soc<0 || rm<0 || !locate(fdt,soc,&n)) return;
    uint32_t bad=0;
    if (!core(fdt,n.core)) bad|=GPU_CORE;
    if (!levels(fdt,n.core)) bad|=GPU_POWER_LEVELS;
    if (!compatible(fdt,n.gmu,"qcom,gpu-gmu") || !on(fdt,n.gmu) ||
        !WORDS(n.gmu,"reg",CORAL_GPU_GMU,0x30000,0x0b290000,0x10000,0x0b490000,0x10000) ||
        !WORDS(n.gmu,"interrupts",0,304,0,0,305,0)) bad|=GPU_GMU;
    if (!compatible(fdt,n.smmu,"qcom,qsmmu-v500") || !on(fdt,n.smmu) ||
        !WORDS(n.smmu,"reg",CORAL_GPU_SMMU,0x10000,0x02cc2000,0x20)) bad|=GPU_SMMU;
    if (!streams(fdt,&n)) bad|=GPU_STREAMS;
    bool zap,clear=regions(fdt,rm,&zap);
    if (!zap || !compatible(fdt,n.hyp,"qcom,pil-tz-generic") || !WORDS(n.hyp,"qcom,pas-id",13) ||
        !is(fdt,n.hyp,"qcom,firmware-name","a640_zap")) bad|=GPU_ZAP;
    if (!compatible(fdt,n.clock,"qcom,gpucc-sm8150") ||
        !WORDS(n.clock,"reg",CORAL_GPU_CC,0x9000)) bad|=GPU_CLOCK;
    if (!is(fdt,n.cx,"regulator-name","gpu_cx_gdsc") || !WORDS(n.cx,"reg",0x02c9106c,4) ||
        !is(fdt,n.gx,"regulator-name","gpu_gx_gdsc") || !WORDS(n.gx,"reg",0x02c9100c,4) ||
        !WORDS(n.hw,"reg",0x02c91540,4)) bad|=GPU_SWITCH;
    // inspect() resolves the RPMh and GCC nodes for the touchscreen.
    if (!map->touch) bad|=GPU_RPMH;
    if (!clear || !map->ram.ready) bad|=GPU_POOL;
    if (!(bad&GPU_POOL))
        for (unsigned i=0;i<sizeof(coral_gpu_pool)/sizeof(*coral_gpu_pool);i++)
            out->pool_mib+=(uint32_t)((coral_gpu_pool[i].end-coral_gpu_pool[i].start)>>20);
    out->failed=bad;
}
