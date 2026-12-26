// SPDX-License-Identifier: MIT
// Strictly for the production Pixel 4 XL DTBO. No assumptions about Flame are safe here.
#include "layout.h"
#include <string.h>
#include <libfdt.h>

_Static_assert(FRAME_BYTES == 17510400, "viewport");
_Static_assert(FRAME_BYTES < CORAL_FB_BYTES, "frame exceeds reservation");

static bool match(const void *fdt, const char *path, const char *key, const char *s)
{
    int n;
    const char *p = fdt_getprop(fdt, fdt_path_offset(fdt, path), key, &n);
    return p && n == (int)strlen(s) + 1 && !memcmp(p, s, n);
}

static bool cells(const void *fdt, const char *path, const char *key,
                  const uint32_t *want, unsigned count)
{
    int n;
    const fdt32_t *p = fdt_getprop(fdt, fdt_path_offset(fdt, path), key, &n);
    if (!p || n != (int)count * 4) return false;
    for (unsigned i = 0; i < count; i++)
        if (fdt32_ld(p + i) != want[i]) return false;
    return true;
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
    if (overlaps(start, size, ARENA, ARENA_BYTES)) r->arena_free = false;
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
        if (start <= ARENA && ARENA + ARENA_BYTES <= start + size) r->arena_free = true;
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
