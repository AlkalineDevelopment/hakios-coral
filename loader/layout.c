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

static bool match(const void *fdt, const char *path, const char *key, const char *s)
{
    return is(fdt,fdt_path_offset(fdt,path),key,s);
}

static bool cells(const void *fdt, const char *path, const char *key,
                  const uint32_t *want, unsigned count)
{
    return words(fdt,fdt_path_offset(fdt,path),key,want,(int)count);
}

#define CELLS(path, key, ...) cells(fdt, path, key, (const uint32_t[]){__VA_ARGS__}, \
                                     sizeof((const uint32_t[]){__VA_ARGS__}) / sizeof(uint32_t))
#define INTC "/soc/interrupt-controller@17a00000"
#define PANEL "/soc/qcom,mdss_mdp@ae00000/qcom,mdss_dsi_s6e3hc2"
#define MODE PANEL "/qcom,mdss-dsi-display-timings/timing@0"
#define RM "/reserved-memory"
#define SPLASH RM "/cont_splash_region"
#define DUMP RM "/disp_rdump_region"

static bool platform(const void *fdt)
{
    // The root board-id can remain zero when the overlay is applied. Use an actual
    // per-board property in the merged tree. Flame has the very same splash range.
    return match(fdt, "/soc/qcom,msm-pcm-routing", "qcom,msm-pcm-config", "coral") &&
           match(fdt, "/psci", "method", "smc") &&
           match(fdt, INTC, "compatible", "arm,gic-v3") &&
           CELLS(INTC, "reg", 0x17a00000, 0x10000, 0x17a60000, 0x100000) &&
           CELLS(INTC, "redistributor-stride", 0, 0x20000) &&
           CELLS("/soc/timer", "clock-frequency", 19200000) &&
           CELLS("/soc", "#address-cells", 1) && CELLS("/soc", "#size-cells", 1) &&
           CELLS("/soc", "ranges", 0, 0, 0, 0xffffffff) &&
           match(fdt, PANEL, "qcom,mdss-dsi-panel-type", "dsi_cmd_mode") &&
           CELLS(MODE, "qcom,mdss-dsi-panel-width", WIDTH) &&
           CELLS(MODE, "qcom,mdss-dsi-panel-height", HEIGHT) &&
           CELLS("/", "#address-cells", 2) && CELLS("/", "#size-cells", 2) &&
           CELLS(RM, "#address-cells", 2) && CELLS(RM, "#size-cells", 2) &&
           CELLS(SPLASH, "reg", 0, CORAL_FB, 0, CORAL_FB_BYTES) &&
           CELLS(DUMP, "reg", 0, CORAL_FB, 0, CORAL_FB_BYTES);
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
    // A pool describes where Linux may allocate later. It cannot allocate fixed
    // reservations, and the probe never starts Linux. It still excludes XNU RAM.
    return alias || pool || !overlaps(start, size, CORAL_FB, CORAL_FB_BYTES);
}

static bool banks(const void *fdt, struct report *r)
{
    int n;
    const fdt32_t *p = fdt_getprop(fdt, fdt_path_offset(fdt, "/memory"), "reg", &n);
    if (!p || n <= 0 || n % 16 || n > 16 * 32) return false;
    bool splash = false;
    for (int i = 0; i < n / 4; i += 4) {
        uint64_t start = read64(p+i), size = read64(p+i+2);
        if (!valid(start, size)) return false;
        for (int j = 0; j < i; j += 4)
            if (overlaps(start, size, read64(p+j), read64(p+j+2))) return false;
        if (start <= CORAL_FB && CORAL_FB + CORAL_FB_BYTES <= start + size) splash = true;
        if (start <= ARENA && ARENA < start + size) r->available = start + size - ARENA;
        ++r->banks;
    }
    return splash;
}

static bool reservations(const void *fdt, struct report *r)
{
    int rm = fdt_path_offset(fdt, RM), n, node;
    if (!fdt_getprop(fdt, rm, "ranges", &n) || n != 0) return false;
    int splash = fdt_path_offset(fdt, SPLASH), dump = fdt_path_offset(fdt, DUMP);
    fdt_for_each_subnode(node, fdt, rm) {
        if (fdt_first_subnode(fdt, node) != -FDT_ERR_NOTFOUND) return false;
        const fdt32_t *reg = fdt_getprop(fdt, node, "reg", &n);
        bool pool = !reg;
        if (pool) {
            const fdt32_t *size = fdt_getprop(fdt, node, "size", &n);
            if (!size || n != 8 || !read64(size)) return false;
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
    int chosen = fdt_path_offset(fdt, "/chosen");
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

bool inspect(const void *fdt, size_t available, struct report *result)
{
    *result = (struct report){0};
    struct report r = {0};
    if (!fdt || ((uintptr_t)fdt & 7) || available > FDT_MAX ||
        fdt_check_full(fdt, available) || !platform(fdt) || !banks(fdt, &r) ||
        !reservations(fdt, &r)) return false;
    r.framebuffer = CORAL_FB;
    r.capacity = CORAL_FB_BYTES;
    r.arena_free = r.available >= ARENA_BYTES;
    *result = r;
    return true;
}

// The third tuple is CNTV. GIC PPI 3 maps to INTID 19 on SM8150.
bool kernel_timer(const void *fdt)
{
    return CELLS("/soc/timer", "interrupts", 1, 1, 0xf08, 1, 2, 0xf08,
                 1, CORAL_VTIMER_PPI, 0xf08, 1, 0, 0xf08);
}

#define UFS "/soc/ufshc@1d84000"
bool storage_node(const void *fdt)
{
#ifdef CORAL_GPT
    // This diagnostic has no IOMMU driver. Do not guess a translated DMA map.
    int ufs = fdt_path_offset(fdt, UFS), soc = fdt_path_offset(fdt, "/soc");
    if (ufs < 0 || soc < 0 || fdt_getprop(fdt, ufs,"iommus",NULL) ||
        fdt_getprop(fdt, ufs,"iommu-map",NULL) || fdt_getprop(fdt, soc,"iommu-map",NULL) ||
        fdt_getprop(fdt, ufs,"dma-ranges",NULL) || fdt_getprop(fdt, soc,"dma-ranges",NULL))
        return false;
#endif
    return match(fdt, UFS, "compatible", "qcom,ufshc") &&
           (match(fdt, UFS, "status", "ok") || match(fdt, UFS, "status", "okay")) &&
           CELLS(UFS, "reg", CORAL_UFS_BASE, 0x2500) &&
           CELLS(UFS, "interrupts", 0, 0x109, 0) &&
           CELLS(UFS, "lanes-per-direction", 2);
}

bool cpu_nodes(const void *fdt)
{
    int cpus = fdt_path_offset(fdt, "/cpus");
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

bool button_nodes(const void *fdt)
{
    int arb = fdt_path_offset(fdt, "/soc/qcom,spmi@c440000");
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
    int up = fdt_path_offset(fdt, "/soc/gpio_keys/vol_up");
    uint32_t ph = fdt_get_phandle(fdt,pins);
    return ph && ph != UINT32_MAX &&
           WORDS(power,"qcom,pon-type",0) && WORDS(power,"linux,code",116) &&
           WORDS(down,"qcom,pon-type",1) && WORDS(down,"linux,code",114) &&
           WORDS(up,"linux,code",115) && WORDS(up,"gpios",ph,6,1);
}

bool touch_nodes(const void *fdt)
{
    int io = fdt_path_offset(fdt, "/soc/pinctrl@03000000");
    if (!is(fdt,io,"compatible","qcom,sm8150-pinctrl") ||
        !WORDS(io,"reg",0x03000000,0xdc2000,0x17c000f0,0x60)) return false;
    uint32_t ph = fdt_get_phandle(fdt,io);
    int spi = fdt_path_offset(fdt,"/soc/spi@890000");
    if (!ph || ph==UINT32_MAX || !is(fdt,spi,"compatible","qcom,spi-geni") ||
        !on(fdt,spi) || !WORDS(spi,"reg",0x890000,0x4000)) return false;
    int st = fdt_subnode_offset(fdt,spi,"touchscreen@0");
    return is(fdt,st,"compatible","st,fts") && on(fdt,st) && WORDS(st,"reg",0) &&
           WORDS(st,"spi-max-frequency",10000000) && WORDS(st,"interrupt-parent",ph) &&
           WORDS(st,"interrupts",122,8) && WORDS(st,"st,irq-gpio",ph,122,0) &&
           WORDS(st,"st,switch_gpio",ph,126,0) && WORDS(st,"st,reset-gpio",ph,127,0);
}
