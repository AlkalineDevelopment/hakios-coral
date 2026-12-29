// SPDX-License-Identifier: MIT
// Host-only reader for trees built by tests/test_gpu.py, used when the pinned
// libfdt is absent. Trusts its input. Never linked into an image.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef uint32_t fdt32_t;
#define FDT_ERR_NOTFOUND 1
#define FDT_ERR_BADSTRUCTURE 11

static inline uint32_t fdt32_ld(const fdt32_t *p)
{
    uint32_t v;
    memcpy(&v,p,4);
    return __builtin_bswap32(v);
}
#define FDT_WORD(t,at) fdt32_ld((const fdt32_t *)(const void *)((const char *)(t)+(at)))
#define FDT_BODY(t) ((int)FDT_WORD(t,8))

// Offset after the token at pos, where pos is relative to the structure block.
static inline int fdt_step(const void *t,int pos,uint32_t *token)
{
    const int at=FDT_BODY(t)+pos;
    *token=FDT_WORD(t,at);
    if (*token==1) return pos+4+(((int)strlen((const char *)t+at+4)+4)&~3);
    if (*token==3) return pos+12+(((int)FDT_WORD(t,at+4)+3)&~3);
    return pos+4;
}

static inline const char *fdt_get_name(const void *t,int node,int *len)
{
    const char *s=(const char *)t+FDT_BODY(t)+node+4;
    if (len) *len=(int)strlen(s);
    return s;
}

static inline const void *fdt_getprop(const void *t,int node,const char *key,int *len)
{
    uint32_t token;
    int pos=fdt_step(t,node,&token);
    for (;;) {
        const int at=FDT_BODY(t)+pos;
        pos=fdt_step(t,pos,&token);
        if (token==4) continue;
        if (token!=3) break;
        if (strcmp((const char *)t+FDT_WORD(t,12)+FDT_WORD(t,at+8),key)) continue;
        if (len) *len=(int)FDT_WORD(t,at+4);
        return (const char *)t+at+12;
    }
    if (len) *len=-FDT_ERR_NOTFOUND;
    return NULL;
}

// Next node at the same depth as the one that `pos` sits inside or after.
static inline int fdt_seek(const void *t,int pos)
{
    for (;;) {
        uint32_t token;
        int next=fdt_step(t,pos,&token);
        if (token==1) return pos;
        if (token==2 || token==9) return -FDT_ERR_NOTFOUND;
        pos=next;
    }
}

static inline int fdt_first_subnode(const void *t,int node)
{
    uint32_t token;
    return node<0 ? node : fdt_seek(t,fdt_step(t,node,&token));
}

static inline int fdt_next_subnode(const void *t,int node)
{
    int depth=0,pos=node;
    do {
        uint32_t token;
        pos=fdt_step(t,pos,&token);
        depth+=token==1 ? 1 : token==2 ? -1 : 0;
    } while (depth);
    return fdt_seek(t,pos);
}

#define fdt_for_each_subnode(node,fdt,parent) \
    for (node=fdt_first_subnode(fdt,parent); node>=0; node=fdt_next_subnode(fdt,node))

static inline int fdt_subnode_offset(const void *t,int parent,const char *unit)
{
    int node;
    fdt_for_each_subnode(node,t,parent) if (!strcmp(fdt_get_name(t,node,NULL),unit)) return node;
    return node;
}

static inline int fdt_path_offset(const void *t,const char *path)
{
    return fdt_subnode_offset(t,0,path+1); // depth one is enough here
}

static inline uint32_t fdt_get_phandle(const void *t,int node)
{
    int len;
    const fdt32_t *p=(const fdt32_t *)fdt_getprop(t,node,"phandle",&len);
    return p && len==4 ? fdt32_ld(p) : 0;
}

static inline int fdt_node_check_compatible(const void *t,int node,const char *s)
{
    int len;
    const char *p=(const char *)fdt_getprop(t,node,"compatible",&len);
    if (!p) return len;
    for (int at=0;at<len;at+=(int)strlen(p+at)+1) if (!strcmp(p+at,s)) return 0;
    return 1;
}

static inline int fdt_get_mem_rsv(const void *t,int n,uint64_t *base,uint64_t *bytes)
{
    int at=(int)FDT_WORD(t,16)+16*n;
    *base=(uint64_t)FDT_WORD(t,at)<<32 | FDT_WORD(t,at+4);
    *bytes=(uint64_t)FDT_WORD(t,at+8)<<32 | FDT_WORD(t,at+12);
    return 0;
}

static inline int fdt_num_mem_rsv(const void *t)
{
    uint64_t base,bytes;
    int n=0;
    while (!fdt_get_mem_rsv(t,n,&base,&bytes) && bytes) n++;
    return n;
}
