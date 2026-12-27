// SPDX-License-Identifier: GPL-2.0-only
// Exercise the relay's OF selection independently of any phone registers.
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdbool.h>

#define __init
#define OF_POPULATED 1
typedef uint32_t u32;
struct property { const char *name; size_t length; const void *value; };
struct device_node {
    const char *path, *compatible;
    unsigned cells, children, refs;
    u32 reg[2];
    bool unavailable, populated;
};
static struct device_node bus, child;
static unsigned calls;
static bool refuse, ignore;
static struct device_node *of_find_node_by_path(const char *path)
{
    struct device_node *n=NULL;
    if (!strcmp(path,bus.path)) n=&bus;
    if (!strcmp(path,child.path)) n=&child;
    if (n) ++n->refs;
    return n;
}
static void of_node_put(struct device_node *np)
{
    if (np) { assert(np->refs>0); --np->refs; }
}
static int of_node_check_flag(struct device_node *np, unsigned flag)
{
    assert(flag==OF_POPULATED);
    return np->populated;
}
static bool of_device_is_available(struct device_node *np) { return !np->unavailable; }
static bool of_device_is_compatible(struct device_node *np,const char *name)
{ return !strcmp(np->compatible,name); }
static int of_property_count_u32_elems(struct device_node *np, const char *key)
{ assert(!strcmp(key,"reg")); return np->cells; }
static int of_property_read_u32_array(struct device_node *np,const char *key,u32 *out,unsigned n)
{
    assert(!strcmp(key,"reg") && n==np->cells && n<=2);
    memcpy(out,np->reg,n*sizeof(*out));
    return 0;
}
static int of_property_read_u32(struct device_node *np,const char *key,u32 *out)
{ return of_property_read_u32_array(np,key,out,1); }
static unsigned of_get_available_child_count(struct device_node *np) { return np->children; }
static int of_update_property(struct device_node *np,struct property *p)
{
    assert(np==&bus && !strcmp(p->name,"status"));
    assert(p->length==sizeof("disabled") && !memcmp(p->value,"disabled",sizeof("disabled")));
    ++calls;
    if (refuse) return -1;
    if (!ignore) np->unavailable=true;
    return 0;
}
#include "../relay/touch_bus.h"

int main(void)
{
    for (unsigned i=0;i<16;++i) {
        bus=(struct device_node){"/soc/spi@890000","qcom,spi-geni",2,1,0,{0x890000,0x4000},false,false};
        child=(struct device_node){"/soc/spi@890000/touchscreen@0","st,fts",1,0,0,{0,0},false,false};
        calls=0;
        refuse=i==14;
        ignore=i==15;
        switch (i) {
        case 1: bus.path="/soc/spi@898000";break;
        case 2: bus.unavailable=true;break;
        case 3: bus.populated=true;break;
        case 4: bus.compatible="qcom,i2c-geni";break;
        case 5: bus.cells=1;break;
        case 6: bus.reg[0]++;break;
        case 7: bus.reg[1]++;break;
        case 8: bus.children++;break;
        case 9: child.path="/soc/spi@890000/other@0";break;
        case 10: child.unavailable=true;break;
        case 11: child.compatible="other";break;
        case 12: child.cells=2;break;
        case 13: child.reg[0]=1;break;
        }
        assert(coral_reserve_touch_bus()==(i==0));
        assert(calls==(unsigned)(i==0 || i>=14));
        assert(bus.unavailable==(i==0 || i==2));
        assert(!bus.refs && !child.refs);
    }
}
