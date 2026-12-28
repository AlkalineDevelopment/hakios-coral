// SPDX-License-Identifier: MIT
// Strictly for the production Pixel 4 XL DTBO. No assumptions about Flame are safe here.
#include "layout.h"
#include <string.h>
#include <libfdt.h>

_Static_assert(FRAME_BYTES == 17510400, "viewport");
_Static_assert(FRAME_BYTES < CORAL_FB_BYTES, "frame exceeds reservation");

// Compare a node's properties without walking the entire tree for every field.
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
    return is(tree, node, "status", "ok") || is(tree, node, "status", "okay");
}

struct nodes {
    int memory, psci, chosen, cpus, rm, soc;
    int timer, intc, pdc, ufs, pinctrl, spi, spmi, keys, route, mdp;
    int panel, mode, mode90, splash, dump, primary, selected;
    int gcc, locator, rsc, l5, l12, l14, l17, tsens0, tsens1, se7, osm, thermal_zones;
};

static int child_of(const void *tree, int parent, const char *unit)
{
    return parent < 0 ? -1 : fdt_subnode_offset(tree,parent,unit);
}

// The full libfdt structural check still precedes this pass. With the MMU
// off, looking up /soc/... from the root for every field took >20 s on Coral.
// Keep only offsets into this one tree, on this call's stack.
static bool locate(const void *fdt, struct nodes *n)
{
    memset(n, 0xff, sizeof(*n));
    int depth = 0, pos = 0, parent = -1;
    while ((pos = fdt_next_node(fdt,pos,&depth)) >= 0 && depth >= 0) {
        if (depth == 1) parent = pos;
        else if (depth != 2 || parent != n->soc) continue;
        int len;
        const char *s = fdt_get_name(fdt,pos,&len);
        if (!s || len <= 0) return false;
#define FIND(member,unit) \
        if (len==(int)sizeof(unit)-1 && !memcmp(s,unit,sizeof(unit)-1)) { \
            if (n->member>=0) return false; \
            n->member=pos; \
            continue; \
        }
        if (depth==1) {
            // Some firmware names the RAM bank memory@<unit-address>.
            if (len > 7 && !memcmp(s,"memory@",7)) {
                if (n->memory>=0) return false;
                n->memory=pos;
                continue;
            }
            FIND(memory,"memory")
            FIND(chosen,"chosen")
            FIND(psci,"psci")
            FIND(soc,"soc")
            FIND(cpus,"cpus")
            FIND(rm,"reserved-memory")
        } else {
            FIND(route,"qcom,msm-pcm-routing")
            FIND(timer,"timer")
            FIND(osm,"qcom,cpucc")
            FIND(tsens0,"tsens@c222000")
            FIND(tsens1,"tsens@c223000")
            FIND(thermal_zones,"thermal-zones")
            FIND(intc,"interrupt-controller@17a00000")
            FIND(pdc,"interrupt-controller@0xb220000")
            FIND(ufs,"ufshc@1d84000")
            FIND(pinctrl,"pinctrl@03000000")
            FIND(spi,"spi@890000")
            FIND(se7,"i2c@89c000")
            FIND(gcc,"qcom,gcc")
            FIND(locator,"qcom,cmd-db@c3f000c")
            FIND(rsc,"mailbox@18220000")
            FIND(l5,"rpmh-regulator-ldoa5")
            FIND(l12,"rpmh-regulator-ldoa12")
            FIND(l14,"rpmh-regulator-ldoa14")
            FIND(l17,"rpmh-regulator-ldoa17")
            FIND(spmi,"qcom,spmi@c440000")
            FIND(keys,"gpio_keys")
            FIND(mdp,"qcom,mdss_mdp@ae00000")
            FIND(primary,"qcom,dsi-display-primary")
            FIND(selected,"qcom,dsi-display@1")
        }
#undef FIND
    }
    if (pos<0 || depth!=-1 || n->memory<0 || n->chosen<0 || n->rm<0 || n->soc<0)
        return false;
    n->splash = child_of(fdt,n->rm,"cont_splash_region");
    n->dump = child_of(fdt,n->rm,"disp_rdump_region");
    n->panel = child_of(fdt,n->mdp,"qcom,mdss_dsi_s6e3hc2");
    int modes = child_of(fdt,n->panel,"qcom,mdss-dsi-display-timings");
    n->mode = child_of(fdt,modes,"timing@0");
    n->mode90 = child_of(fdt,modes,"timing@1");
    return true;
}

static bool platform(const void *fdt, const struct nodes *n)
{
    // The root board-id can remain zero after the overlay. Flame and Coral
    // share a splash range, so also require the XL audio and panel definitions.
    return is(fdt,n->route,"qcom,msm-pcm-config","coral") &&
           is(fdt,n->psci,"method","smc") &&
           is(fdt,n->intc,"compatible","arm,gic-v3") &&
           WORDS(n->intc,"reg",0x17a00000,0x10000,0x17a60000,0x100000) &&
           WORDS(n->intc,"redistributor-stride",0,0x20000) &&
           WORDS(n->timer,"clock-frequency",19200000) &&
           WORDS(n->soc,"#address-cells",1) && WORDS(n->soc,"#size-cells",1) &&
           WORDS(n->soc,"ranges",0,0,0,0xffffffff) &&
           is(fdt,n->panel,"qcom,mdss-dsi-panel-type","dsi_cmd_mode") &&
           WORDS(n->mode,"qcom,mdss-dsi-panel-width",WIDTH) &&
           WORDS(n->mode,"qcom,mdss-dsi-panel-height",HEIGHT) &&
           WORDS(0,"#address-cells",2) && WORDS(0,"#size-cells",2) &&
           WORDS(n->rm,"#address-cells",2) && WORDS(n->rm,"#size-cells",2) &&
           WORDS(n->splash,"reg",0,CORAL_FB,0,CORAL_FB_BYTES) &&
           WORDS(n->dump,"reg",0,CORAL_FB,0,CORAL_FB_BYTES);
}

static bool display_mode(const void *fdt, int mode, unsigned hz)
{
    return WORDS(mode,"qcom,mdss-dsi-panel-width",WIDTH) &&
           WORDS(mode,"qcom,mdss-dsi-panel-height",HEIGHT) &&
           WORDS(mode,"qcom,mdss-dsi-panel-framerate",hz) &&
           is(fdt,mode,"qcom,compression-mode","dsc") &&
           WORDS(mode,"qcom,mdss-dsc-slice-width",720) &&
           WORDS(mode,"qcom,mdss-dsc-slice-height",40) &&
           WORDS(mode,"qcom,mdss-dsc-slice-per-pkt",1) &&
           WORDS(mode,"qcom,mdss-dsc-bit-per-component",8) &&
           WORDS(mode,"qcom,mdss-dsc-bit-per-pixel",8);
}

static bool panel_nodes(const void *fdt, const struct nodes *n)
{
    int io=n->pinctrl;
    if (io<0 || n->selected<0 || n->primary<0 ||
        !is(fdt,io,"compatible","qcom,sm8150-pinctrl") ||
        !WORDS(io,"reg",0x03000000,0xdc2000,0x17c000f0,0x60)) return false;
    int te=child_of(fdt,child_of(fdt,io,"pmx_sde_te"),"sde_te_active");
    int mux=child_of(fdt,te,"mux");
    uint32_t pin=fdt_get_phandle(fdt,io), panel=fdt_get_phandle(fdt,n->panel);
    uint32_t te_id=te<0 ? 0 : fdt_get_phandle(fdt,te);
    int len;
    const fdt32_t *states=fdt_getprop(fdt,n->primary,"pinctrl-0",&len);
    return pin && pin!=UINT32_MAX && panel && panel!=UINT32_MAX &&
           te_id && te_id!=UINT32_MAX && states && len==8 && fdt32_ld(states+1)==te_id &&
           is(fdt,mux,"pins","gpio8") && is(fdt,mux,"function","mdp_vsync") &&
           is(fdt,n->selected,"qcom,display-type","primary") &&
           WORDS(n->selected,"qcom,dsi-panel",panel) &&
           fdt_getprop(fdt,n->selected,"qcom,dsi-display-active",NULL) &&
           WORDS(n->primary,"qcom,platform-te-gpio",pin,8,0) &&
           WORDS(n->primary,"qcom,panel-te-source",0) &&
           fdt_getprop(fdt,n->panel,"qcom,mdss-dsi-te-using-te-pin",NULL) &&
           display_mode(fdt,n->mode,60) && display_mode(fdt,n->mode90,90);
}

static uint64_t read64(const fdt32_t *p)
{
    return ((uint64_t)fdt32_ld(p) << 32) | fdt32_ld(p + 1);
}

static bool valid(uint64_t base, uint64_t bytes)
{
    return bytes && base <= UINT64_MAX - bytes;
}

static bool overlaps(uint64_t a, uint64_t n, uint64_t b, uint64_t m)
{
    return a < b + m && b < a + n;
}

static bool exclude(struct report *r, uint64_t start, uint64_t size, bool alias, bool pool)
{
    if (!valid(start, size)) return false;
    if (start+size > ARENA && start < ARENA+r->available)
        r->available = start <= ARENA ? 0 : start - ARENA;
    if (!pool && (overlaps(start,size,CORAL_DMA,CORAL_DMA_SIZE) ||
                  overlaps(start,size,CORAL_HI,CORAL_HI_END-CORAL_HI)))
        r->ram.clear=false;
    // A pool describes where Linux may allocate later. It cannot allocate fixed
    // reservations, and the probe never starts Linux. It still excludes XNU RAM.
    return alias || pool || !overlaps(start, size, CORAL_FB, CORAL_FB_BYTES);
}

static bool banks(const void *fdt, struct report *r, int memory)
{
    int n;
    const fdt32_t *p = fdt_getprop(fdt, memory, "reg", &n);
    if (!p || n <= 0 || n % 16 || n > 16 * 32) return false;
    bool splash = false;
    r->ram.valid_pools=true;
    r->ram.clear=true;
    for (int i = 0; i < n / 4; i += 4) {
        uint64_t start = read64(p+i), size = read64(p+i+2);
        if (!valid(start, size)) return false;
        for (int j = 0; j < i; j += 4)
            if (overlaps(start, size, read64(p+j), read64(p+j+2))) return false;
        if (start <= CORAL_FB && CORAL_FB + CORAL_FB_BYTES <= start + size) splash = true;
        if (start <= ARENA && ARENA < start + size) r->available = start + size - ARENA;
        if (start==CORAL_LO) r->ram.low_end=start+size;
        if (start<=ARENA && ARENA<start+size) {
            r->ram.high_start=start;
            r->ram.high_end=start+size;
        }
        ++r->banks;
    }
    return splash;
}

// An alloc-ranges tuple limits placement. It need not be reserved in full.
// Recognize only the eight stock requests. Every accepted pool fits in the
// lower bank in table order and every offset is naturally 4 MiB aligned.
static bool dma_request(const void *fdt, int node, uint64_t size, struct bank_plan *ram)
{
    static const struct {
        char name[24];
        uint32_t mib;
    } expected[] = {
        {"adsp_region",16}, {"cdsp_region",4}, {"user_contig_region",16},
        {"qseecom_ta_region",16}, {"sp_region",8}, {"secure_display_region",92},
        {"mem_dump_region",36}, {"linux,cma",40},
    };
    int n;
    const char *name=fdt_get_name(fdt,node,&n);
    if (!name || n<1 || !is(fdt,node,"compatible","shared-dma-pool") ||
        !WORDS(node,"alloc-ranges",0,0,0,0xffffffff) ||
        !fdt_getprop(fdt,node,"reusable",&n) || n ||
        fdt_getprop(fdt,node,"no-map",NULL) || (size & 0x3fffff)) return false;
    for (unsigned i=0; i<sizeof(expected)/sizeof(*expected); ++i) {
        if (strlen(name)!=strlen(expected[i].name) ||
            memcmp(name,expected[i].name,strlen(name))) continue;
        if ((ram->mask & (1u<<i)) || size!=((uint64_t)expected[i].mib<<20)) return false;
        if (i==6) {
            if (fdt_getprop(fdt,node,"alignment",NULL)) return false;
        } else if (!WORDS(node,"alignment",0,0x400000)) return false;
        ram->mask|=1u<<i;
        ram->pools+=size;
        return true;
    }
    return false;
}

static bool reservations(const void *fdt, struct report *r, const struct nodes *nodes)
{
    int rm = nodes->rm, n, node;
    if (!fdt_getprop(fdt, rm, "ranges", &n) || n != 0) return false;
    int splash = nodes->splash, dump = nodes->dump;
    fdt_for_each_subnode(node, fdt, rm) {
        if (fdt_first_subnode(fdt, node) != -FDT_ERR_NOTFOUND) return false;
        const fdt32_t *reg = fdt_getprop(fdt, node, "reg", &n);
        bool pool = !reg;
        if (pool) {
            const fdt32_t *size = fdt_getprop(fdt, node, "size", &n);
            if (!size || n != 8 || !read64(size)) return false;
            if (!dma_request(fdt,node,read64(size),&r->ram)) r->ram.valid_pools=false;
            reg = fdt_getprop(fdt, node, "alloc-ranges", &n);
            if (!reg) return false;
        }
        if (n <= 0 || n % 16) return false;
        for (int i = 0; i < n / 4; i += 4) {
            if (!exclude(r, read64(reg+i), read64(reg+i+2), node == splash || node == dump, pool))
                return false;
            if (pool) ++r->dynamic;
            else ++r->fixed;
        }
    }
    if (node != -FDT_ERR_NOTFOUND) return false;
    int count = fdt_num_mem_rsv(fdt);
    if (count < 0) return false;
    for (int i = 0; i < count; ++i) {
        uint64_t a, nbytes;
        if (fdt_get_mem_rsv(fdt, i, &a, &nbytes) || !exclude(r, a, nbytes, false, false))
            return false;
        ++r->reserved;
    }
    // An Android ramdisk is often external to the image.
    int chosen = nodes->chosen;
    if (chosen < 0) return false;
    int ns, ne;
    const fdt32_t *start = fdt_getprop(fdt, chosen, "linux,initrd-start", &ns);
    const fdt32_t *end = fdt_getprop(fdt, chosen, "linux,initrd-end", &ne);
    if (start || end) {
        if (!start || !end || ns != ne || (ns != 4 && ns != 8)) return false;
        uint64_t a = ns == 8 ? read64(start) : fdt32_ld(start);
        uint64_t b = ns == 8 ? read64(end) : fdt32_ld(end);
        if (b <= a || !exclude(r, a, b-a, false, false)) return false;
    }
    return true;
}

// The third tuple is CNTV. GIC PPI 3 maps to INTID 19 on SM8150.
static bool kernel_timer(const void *fdt, int timer)
{
    return WORDS(timer, "interrupts", 1, 1, 0xf08, 1, 2, 0xf08,
                 1, CORAL_VTIMER_PPI, 0xf08, 1, 0, 0xf08);
}

static bool storage_node(const void *fdt, const struct nodes *n)
{
    int ufs = n->ufs;
#ifdef CORAL_GPT
    // This diagnostic has no IOMMU driver. Do not guess a translated DMA map.
    int soc = n->soc;
    if (ufs < 0 || soc < 0 || fdt_getprop(fdt, ufs,"iommus",NULL) ||
        fdt_getprop(fdt, ufs,"iommu-map",NULL) || fdt_getprop(fdt, soc,"iommu-map",NULL) ||
        fdt_getprop(fdt, ufs,"dma-ranges",NULL) || fdt_getprop(fdt, soc,"dma-ranges",NULL))
        return false;
#endif
    return is(fdt, ufs, "compatible", "qcom,ufshc") &&
           (is(fdt, ufs, "status", "ok") || is(fdt, ufs, "status", "okay")) &&
           WORDS(ufs, "reg", CORAL_UFS_BASE, 0x2500) &&
           WORDS(ufs, "interrupts", 0, 0x109, 0) &&
           WORDS(ufs, "lanes-per-direction", 2);
}

static bool cpu_nodes(const void *fdt, int cpus)
{
    if (!WORDS(cpus, "#address-cells", 2) || !WORDS(cpus, "#size-cells", 0)) return false;
    int child;
    unsigned mask = 0;
    fdt_for_each_subnode(child,fdt,cpus) {
        if (!is(fdt,child,"device_type","cpu")) continue;
        int n;
        const fdt32_t *reg = fdt_getprop(fdt,child,"reg",&n);
        if (!reg || n!=8 || !is(fdt,child,"enable-method","psci")) return false;
        uint64_t mpidr=read64(reg);
        if (mpidr & ~UINT64_C(0x700)) return false;
        unsigned bit=1u<<(mpidr>>8);
        if (mask & bit) return false;
        mask |= bit;
    }
    return child == -FDT_ERR_NOTFOUND && mask == 255;
}

static bool button_nodes(const void *fdt, const struct nodes *n)
{
    int arb = n->spmi;
    if (!is(fdt,arb,"compatible","qcom,spmi-pmic-arb") || !WORDS(arb,"qcom,ee",0) ||
        !WORDS(arb,"reg",0x0c440000,0x1100,0x0c600000,0x02000000,0x0e600000,0x100000,
               0x0e700000,0xa0000,0x0c40a000,0x26000)) return false;
    int chip = fdt_subnode_offset(fdt, arb, "qcom,pm8150@0");
    if (!is(fdt,chip,"compatible","qcom,spmi-pmic") || !WORDS(chip,"reg",0,0)) return false;
    int pon = fdt_subnode_offset(fdt, chip, "qcom,power-on@800");
    int pins = fdt_subnode_offset(fdt, chip, "pinctrl@c000");
    if (!is(fdt,pon,"compatible","qcom,qpnp-power-on") || !WORDS(pon,"reg",0x800,0x100) ||
        !is(fdt,pins,"compatible","qcom,spmi-gpio")) return false;
    int power = fdt_subnode_offset(fdt,pon,"qcom,pon_1");
    int down = fdt_subnode_offset(fdt,pon,"qcom,pon_2");
    int up = child_of(fdt,n->keys,"vol_up");
    uint32_t ph = fdt_get_phandle(fdt,pins);
    return ph && ph != UINT32_MAX &&
           WORDS(power,"qcom,pon-type",0) && WORDS(power,"linux,code",116) &&
           WORDS(down,"qcom,pon-type",1) && WORDS(down,"linux,code",114) &&
           WORDS(up,"linux,code",115) && WORDS(up,"gpios",ph,6,1);
}

static bool skin_nodes(const void *fdt,const struct nodes *n)
{
    int chip=child_of(fdt,n->spmi,"qcom,pm8150l@4");
    int adc=child_of(fdt,chip,"vadc@3100"),tm=child_of(fdt,chip,"adc_tm@3500");
    int s=child_of(fdt,adc,"sdm_therm"),zone=child_of(fdt,tm,"sdm_therm");
    int size=-1;
    if (s<0 || zone<0 || !is(fdt,chip,"compatible","qcom,spmi-pmic") || !WORDS(chip,"reg",4,0) ||
        !is(fdt,adc,"compatible","qcom,spmi-adc5") || !WORDS(adc,"reg",0x3100,0x100) ||
        !is(fdt,tm,"compatible","qcom,adc-tm5") || !WORDS(tm,"reg",0x3500,0x100) ||
        !WORDS(adc,"qcom,adc-vdd-reference",1875) || !is(fdt,s,"label","sdm_therm") ||
        !WORDS(s,"reg",0x4e) || !WORDS(zone,"reg",0x4e) || !WORDS(s,"qcom,pre-scaling",1,1) ||
        !WORDS(s,"qcom,hw-settle-time",200)) return false;
    // The Android engine and the reported SKIN zone must identify the
    // same monitor and channel as the user ADC configuration.
    uint32_t ph=fdt_get_phandle(fdt,tm);
    int engine=child_of(fdt,n->thermal_zones,"sdm-therm");
    int monitor=child_of(fdt,n->thermal_zones,"sdm-therm-monitor");
    return ph && ph!=UINT32_MAX && WORDS(engine,"thermal-sensors",ph,0x4e) &&
        WORDS(monitor,"thermal-sensors",ph,0x4e) &&
        fdt_getprop(fdt,s,"qcom,ratiometric",&size) && size==0;
}

static bool charger_nodes(const void *fdt,const struct nodes *n)
{
    int chip=child_of(fdt,n->spmi,"qcom,pm8150b@2");
    int bms=child_of(fdt,chip,"google,bms");
    int chg=child_of(fdt,bms,"sm8150_bms,chgr@1000");
    int config=child_of(fdt,n->soc,"google,charger");
    int cell=child_of(fdt,n->soc,"google,battery");
    return is(fdt,chip,"compatible","qcom,spmi-pmic") && WORDS(chip,"reg",2,0) &&
        is(fdt,bms,"compatible","google,sm8150_bms") && is(fdt,bms,"google,psy-name","charger") &&
        WORDS(chg,"reg",0x1000,0x100) && is(fdt,config,"compatible","google,charger") &&
        is(fdt,config,"google,chg-power-supply","charger") &&
        WORDS(config,"google,thermal-mitigation",3700000,1850000,925000,500000) &&
        WORDS(config,"google,chg-cc-tolerance",25) &&
        is(fdt,cell,"compatible","google,battery") &&
        WORDS(cell,"google,chg-temp-limits",0,100,200,420,460,480,550) &&
        WORDS(cell,"google,chg-cc-limits",30,10,0,50,30,30,100,70,50,80,50,50,50,50,0,30,0,0) &&
        WORDS(cell,"google,fv-uv-resolution",25000) &&
        WORDS(cell,"google,chg-cv-limits",4200000,4300000,4400000);
}

static bool rpmh_nodes(const void *fdt,const struct nodes *n)
{
    int reserved=child_of(fdt,n->rm,"xbl_aop_mem");
    if (n->rsc<0 || n->locator<0 || reserved<0) return false;
    uint32_t mbox=fdt_get_phandle(fdt,n->rsc);
    return mbox && mbox!=UINT32_MAX &&
        is(fdt,n->locator,"compatible","qcom,cmd-db") &&
        WORDS(n->locator,"reg",0x0c3f000c,8) &&
        WORDS(reserved,"reg",0,0x85e00000,0,0x140000) &&
        fdt_getprop(fdt,reserved,"no-map",NULL) &&
        is(fdt,n->rsc,"compatible","qcom,tcs-drv") && is(fdt,n->rsc,"label","apps_rsc") &&
        WORDS(n->rsc,"reg",0x18220000,0x100,0x18220d00,0x3000) &&
        WORDS(n->rsc,"qcom,drv-id",2) && WORDS(n->rsc,"qcom,tcs-config",2,2,0,3,1,3,3,1);
}

static bool rpmh_supply(const void *fdt, int supply, uint32_t mbox, const char *name,
                         const char *child, const char *label, uint32_t min, uint32_t max,
                         int consumer, const char *rail)
{
    int reg = child_of(fdt, supply, child);
    if (reg < 0) return false;
    uint32_t ph = fdt_get_phandle(fdt, reg);
    return ph && ph != UINT32_MAX && is(fdt,supply,"compatible","qcom,rpmh-vrm-regulator") &&
           is(fdt,supply,"qcom,regulator-type","pmic5-ldo") &&
           is(fdt,supply,"qcom,resource-name",name) && WORDS(supply,"mboxes",mbox,0) &&
           (fdt_getprop(fdt,reg,"status",NULL) ? on(fdt,reg) : min==max) &&
           is(fdt,reg,"regulator-name",label) &&
           WORDS(reg,"regulator-min-microvolt",min) && WORDS(reg,"regulator-max-microvolt",max) &&
           WORDS(consumer,rail,ph);
}

// Only the performance controller has ISENS supplies. Both are fixed
// active-only references. Google's 20 mA load selects HPM on both LDOs.
static bool lmh_supplies(const void *fdt,const struct nodes *n,int hw)
{
    if (!rpmh_nodes(fdt,n)) return false;
    uint32_t mbox=fdt_get_phandle(fdt,n->rsc);
    for (unsigned i=0;i<2;i++) {
        int supply=i ? n->l5 : n->l12;
        const char *child=i ? "regulator-pm8150-l5-ao" : "regulator-pm8150-l12-ao";
        int reg=child_of(fdt,supply,child);
        unsigned uv=i ? 880000 : 1800000;
        const char *settings=i ? "isens-vref-0p8-settings" : "isens-vref-1p8-settings";
        if (reg<0 || (fdt_getprop(fdt,supply,"status",NULL) && !on(fdt,supply)) ||
            !rpmh_supply(fdt,supply,mbox,i ? "ldoa5" : "ldoa12",child,
                         i ? "pm8150_l5_ao" : "pm8150_l12_ao",uv,uv,hw,
                         i ? "isens_vref_0p8-supply" : "isens_vref_1p8-supply") ||
            !WORDS(reg,"qcom,set",1) || !WORDS(reg,"qcom,init-voltage",uv) ||
            !WORDS(supply,"qcom,supported-modes",2,4) ||
            !WORDS(supply,"qcom,mode-threshold-currents",0,1) ||
            !WORDS(hw,settings,uv,uv,20000)) return false;
    }
    return true;
}

static bool touch_nodes(const void *fdt, const struct nodes *n)
{
    int io = n->pinctrl;
    if (!is(fdt,io,"compatible","qcom,sm8150-pinctrl") ||
        !WORDS(io,"reg",0x03000000,0xdc2000,0x17c000f0,0x60)) return false;
    uint32_t ph = fdt_get_phandle(fdt,io);
    int spi = n->spi;
    if (!ph || ph==UINT32_MAX || !is(fdt,spi,"compatible","qcom,spi-geni") ||
        !on(fdt,spi) || !WORDS(spi,"reg",0x890000,0x4000)) return false;
    int st = fdt_subnode_offset(fdt,spi,"touchscreen@0");
    if (n->gcc < 0 || st < 0 || !rpmh_nodes(fdt,n)) return false;
    uint32_t clock = fdt_get_phandle(fdt,n->gcc), mbox = fdt_get_phandle(fdt,n->rsc);
    if (!clock || clock==UINT32_MAX || !mbox || mbox==UINT32_MAX ||
        !WORDS(n->gcc,"reg",0x100000,0x1f0000) ||
        fdt_node_check_compatible(fdt,n->gcc,"qcom,gcc-sm8150-v2") ||
        !WORDS(spi,"clocks",clock,0x59,clock,0x79,clock,0x7a) ||
        !rpmh_supply(fdt,n->l14,mbox,"ldoa14","regulator-pm8150-l14","pm8150_l14",
                      1800000,1840000,st,"vdd-supply") ||
        !rpmh_supply(fdt,n->l17,mbox,"ldoa17","regulator-pm8150-l17","pm8150_l17",
                      2856000,3008000,st,"avdd-supply")) return false;
    return WORDS(st,"st,disp-rate-gpio",ph,128,0) &&
           is(fdt,st,"compatible","st,fts") && on(fdt,st) && WORDS(st,"reg",0) &&
           WORDS(st,"spi-max-frequency",10000000) && WORDS(st,"interrupt-parent",ph) &&
           WORDS(st,"interrupts",122,8) && WORDS(st,"st,irq-gpio",ph,122,0) &&
           WORDS(st,"st,switch_gpio",ph,126,0) && WORDS(st,"st,reset-gpio",ph,127,0);
}

static bool gauge_pins(const void *fdt, int bus, int group, bool sleep)
{
    static const char pins[]="gpio98\0gpio99";
    int state=child_of(fdt,group,sleep ? "qupv3_se7_i2c_sleep" : "qupv3_se7_i2c_active");
    int mux=child_of(fdt,state,"mux"), cfg=child_of(fdt,state,"config");
    if (mux<0 || cfg<0) return false;
    uint32_t ph=fdt_get_phandle(fdt,state);
    if (!ph || ph==UINT32_MAX || !WORDS(bus,sleep ? "pinctrl-1" : "pinctrl-0",ph) ||
        !is(fdt,mux,"function",sleep ? "gpio" : "qup7") || !WORDS(cfg,"drive-strength",2) ||
        !fdt_getprop(fdt,cfg,sleep ? "bias-pull-up" : "bias-disable",NULL)) return false;
    for (int i=0; i<2; i++) {
        int len;
        const char *pair=fdt_getprop(fdt,i ? cfg : mux,"pins",&len);
        if (!pair || len!=(int)sizeof(pins) || memcmp(pair,pins,sizeof(pins))) return false;
    }
    return true;
}

static bool gauge_nodes(const void *fdt, const struct nodes *n)
{
    int bus=n->se7, gauge=child_of(fdt,bus,"max1720x@36");
    int group=child_of(fdt,n->pinctrl,"qupv3_se7_i2c_pins");
    if (gauge<0 || group<0 || n->gcc<0) return false;
    uint32_t clock=fdt_get_phandle(fdt,n->gcc);
    static const char names[]="m5db\0nvram";
    int len;
    const char *regnames=fdt_getprop(fdt,gauge,"reg-names",&len);
    return regnames && len==(int)sizeof(names) && !memcmp(regnames,names,sizeof(names)) &&
           is(fdt,bus,"compatible","qcom,i2c-geni") && on(fdt,bus) &&
           WORDS(bus,"reg",0x89c000,0x4000) && WORDS(bus,"qcom,clk-freq-out",400000) &&
           WORDS(bus,"#address-cells",1) && WORDS(bus,"#size-cells",0) &&
           is(fdt,gauge,"compatible","maxim,max1720x") && WORDS(gauge,"reg",0x36,0x0b) &&
           (!fdt_getprop(fdt,gauge,"status",NULL) || on(fdt,gauge)) &&
           fdt_getprop(fdt,gauge,"maxim,max1730x-compat",NULL) &&
           is(fdt,n->pinctrl,"compatible","qcom,sm8150-pinctrl") &&
           WORDS(n->pinctrl,"reg",0x03000000,0xdc2000,0x17c000f0,0x60) &&
           gauge_pins(fdt,bus,group,false) && gauge_pins(fdt,bus,group,true) &&
           clock && clock!=UINT32_MAX && WORDS(n->gcc,"reg",0x100000,0x1f0000) &&
           !fdt_node_check_compatible(fdt,n->gcc,"qcom,gcc-sm8150-v2") &&
           WORDS(bus,"clocks",clock,0x5f,clock,0x79,clock,0x7a);
}

// The clock survey reads only OSM status on this exact SM8150 layout.
// Supporting a different layout must not be inferred from the CPU model.
static bool osm_node(const void *fdt, int node)
{
    static const char names[]="osm_l3_base\0osm_pwrcl_base\0osm_perfcl_base\0osm_perfpcl_base";
    if (node<0 || !is(fdt,node,"compatible","qcom,clk-cpu-osm") ||
        !WORDS(node,"reg",0x18321000,0x1400,0x18323000,0x1400,
                           0x18325800,0x1400,0x18327800,0x1400)) return false;
    int len;
    const char *reg=fdt_getprop(fdt,node,"reg-names",&len);
    return reg && len==(int)sizeof(names) && !memcmp(reg,names,sizeof(names)) &&
        (!fdt_getprop(fdt,node,"status",NULL) || on(fdt,node));
}

static bool tsens_node(const void *fdt, int node, uint32_t srot, uint32_t tm)
{
    static const char names[]="tsens_srot_physical\0tsens_tm_physical";
    if (!is(fdt,node,"compatible","qcom,tsens24xx") ||
        !WORDS(node,"reg",srot,4,tm,0x1ff)) return false;
    int length;
    const char *value=fdt_getprop(fdt,node,"reg-names",&length);
    if (!value || length!=(int)sizeof(names) || memcmp(value,names,sizeof(names))) return false;
    return !fdt_getprop(fdt,node,"status",NULL) || on(fdt,node);
}

// The two limits controllers do not have the same topology as the three
// frequency tables. Resolve all phandles in the live tree before opting in.
static bool lmh_nodes(const void *fdt,const struct nodes *n)
{
    static const char *const blocks[]={"qcom,limits-dcvs@18358800","qcom,limits-dcvs@18350800"};
    static const char *const zones[]={"lmh-dcvs-00","lmh-dcvs-01"};
    uint32_t controllers[2],cpu[8],sensor=fdt_get_phandle(fdt,n->tsens0);
    if (!sensor || sensor==UINT32_MAX) return false;
    // The SM8150 PDC uses the parent's GIC interrupt specifier unchanged.
    if (n->pdc<0 || n->intc<0 || !is(fdt,n->pdc,"compatible","qcom,pdc-sm8150") ||
        !WORDS(n->pdc,"reg",0x0b220000,0x400) || !WORDS(n->pdc,"#interrupt-cells",3) ||
        !WORDS(n->intc,"#interrupt-cells",3) ||
        !WORDS(0,"interrupt-parent",fdt_get_phandle(fdt,n->pdc)) ||
        !WORDS(n->pdc,"interrupt-parent",fdt_get_phandle(fdt,n->intc)) ||
        fdt_getprop(fdt,n->soc,"interrupt-parent",NULL) ||
        fdt_getprop(fdt,n->osm,"interrupt-parent",NULL)) return false;
    for (unsigned i=0;i<2;i++) {
        int hw=child_of(fdt,n->osm,blocks[i]);
        int z=child_of(fdt,n->thermal_zones,zones[i]);
        int t=child_of(fdt,child_of(fdt,z,"trips"),"active-config");
        if (hw<0 || z<0 || t<0 || (i && !lmh_supplies(fdt,n,hw))) return false;
        uint32_t ph=fdt_get_phandle(fdt,hw);
        if (!ph || ph==UINT32_MAX || (i && ph==controllers[0]) ||
            !is(fdt,hw,"compatible","qcom,msm-hw-limits") ||
            (fdt_getprop(fdt,hw,"status",NULL) && !on(fdt,hw)) ||
            fdt_getprop(fdt,hw,"qcom,legacy-lmh-enable",NULL) ||
            fdt_getprop(fdt,hw,"qcom,plat-mitigation-disable",NULL) ||
            fdt_getprop(fdt,hw,"interrupt-parent",NULL) ||
            fdt_getprop(fdt,hw,"interrupts-extended",NULL) ||
            !WORDS(hw,"#thermal-sensor-cells",0) ||
            !WORDS(hw,"qcom,affinity",i) || !WORDS(hw,"interrupts",0,32+i,4) ||
            !WORDS(hw,"reg",i ? 0x18350800 : 0x18358800,0x1000,
                  i ? 0x18325800 : 0x18323000,0x1000) ||
            !WORDS(z,"thermal-sensors",ph) || fdt_getprop(fdt,z,"disable-thermal-zone",NULL) ||
            !is(fdt,z,"thermal-governor","user_space") || !is(fdt,t,"type","passive") ||
            !WORDS(t,"temperature",85000) || !WORDS(t,"hysteresis",25000)) return false;
        controllers[i]=ph;
    }
    int child;
    unsigned mask=0;
    fdt_for_each_subnode(child,fdt,n->cpus) {
        if (!is(fdt,child,"device_type","cpu")) continue;
        int len;
        const fdt32_t *reg=fdt_getprop(fdt,child,"reg",&len);
        if (!reg || len!=8 || (read64(reg)&~UINT64_C(0x700))) return false;
        unsigned id=(unsigned)(read64(reg)>>8);
        cpu[id]=fdt_get_phandle(fdt,child);
        if (!cpu[id] || cpu[id]==UINT32_MAX ||
            !WORDS(child,"qcom,lmh-dcvs",controllers[id>=4])) return false;
        mask|=1u<<id;
    }
    if (mask!=255 || child!=-FDT_ERR_NOTFOUND) return false;
    // A1..4 have one input per efficiency core. A7..10 and A11..14
    // are two independent inputs per performance core, including CPU7.
    for (unsigned i=0;i<12;i++) {
        char zone[]="cpu-0-0-step",trip[]="cpu00-config",map[]="cpu00_cdev";
        zone[4]=trip[3]=map[3]=i<4 ? '0' : '1';
        zone[6]=trip[4]=map[4]=(char)('0'+(i<4 ? i : i-4));
        int z=child_of(fdt,n->thermal_zones,zone);
        int t=child_of(fdt,child_of(fdt,z,"trips"),trip);
        int c=child_of(fdt,child_of(fdt,z,"cooling-maps"),map);
        if (t<0 || c<0) return false;
        uint32_t ph=fdt_get_phandle(fdt,t);
        unsigned id=i<4 ? i : 4+(i&3);
        if (!ph || ph==UINT32_MAX || !WORDS(z,"thermal-sensors",sensor,i<4 ? i+1 : i+3) ||
            fdt_getprop(fdt,z,"disable-thermal-zone",NULL) ||
            !is(fdt,z,"thermal-governor","step_wise") || !is(fdt,t,"type","passive") ||
            !WORDS(t,"temperature",110000) || !WORDS(t,"hysteresis",10000) ||
            !WORDS(c,"trip",ph) || !WORDS(c,"cooling-device",cpu[id],0xfffffffe,0xfffffffe))
            return false;
    }
    int pop=child_of(fdt,n->thermal_zones,"pop-mem-step");
    int trip=child_of(fdt,child_of(fdt,pop,"trips"),"pop-trip");
    int maps=child_of(fdt,pop,"cooling-maps");
    if (trip<0 || maps<0 || !WORDS(pop,"thermal-sensors",fdt_get_phandle(fdt,n->tsens1),3) ||
        !WORDS(pop,"polling-delay-passive",10) || !is(fdt,pop,"thermal-governor","step_wise") ||
        !is(fdt,trip,"type","passive") || !WORDS(trip,"temperature",95000) ||
        !WORDS(trip,"hysteresis",0)) return false;
    for (unsigned i=4;i<8;i++) {
        char name[]="pop_cdev4";
        name[8]=(char)('0'+i);
        int c=child_of(fdt,maps,name);
        if (c<0 || !WORDS(c,"trip",fdt_get_phandle(fdt,trip)) ||
            !WORDS(c,"cooling-device",cpu[i],0xffffffff,0xfffffffd)) return false;
    }
    return true;
}

bool inspect(const void *fdt, size_t available, struct report *result)
{
    *result = (struct report){0};
    struct report r = {0};
    struct nodes n;
    if (!fdt || ((uintptr_t)fdt & 7) || available > FDT_MAX ||
        fdt_check_full(fdt, available) || !locate(fdt,&n) || !platform(fdt,&n) ||
        !banks(fdt,&r,n.memory) || !reservations(fdt,&r,&n)) return false;
    // No part of the bootloader, kernel or DMA region is touched to test it.
    r.ram.ready = r.banks==2 && r.ram.low_end==CORAL_LO_END &&
        r.ram.high_start==CORAL_HI && r.ram.high_end==CORAL_HI_END &&
        r.ram.valid_pools && r.ram.mask==255 && r.dynamic==8 &&
        r.ram.pools==CORAL_DMA_SIZE && r.ram.clear &&
        !fdt_getprop(fdt,n.memory,"linux,usable-memory",NULL) &&
        !fdt_getprop(fdt,n.chosen,"linux,usable-memory-range",NULL);
    r.framebuffer = CORAL_FB;
    r.capacity = CORAL_FB_BYTES;
    r.arena_free = r.available >= ARENA_BYTES;
    r.timer = kernel_timer(fdt,n.timer);
    r.tsens = tsens_node(fdt,n.tsens0,0x0c222000,0x0c263000) &&
              tsens_node(fdt,n.tsens1,0x0c223000,0x0c265000);
    r.gauge = gauge_nodes(fdt,&n);
    r.osm = osm_node(fdt,n.osm);
    r.storage = storage_node(fdt,&n);
    r.cpus = cpu_nodes(fdt,n.cpus);
    r.buttons = button_nodes(fdt,&n);
    r.skin=r.buttons && skin_nodes(fdt,&n);
    r.fcc=r.skin && r.gauge && charger_nodes(fdt,&n);
    r.lmh=r.osm && r.tsens && r.cpus && r.fcc && lmh_nodes(fdt,&n);
    r.touch = touch_nodes(fdt,&n);
    r.panel = panel_nodes(fdt,&n);
    *result = r;
    return true;
}
