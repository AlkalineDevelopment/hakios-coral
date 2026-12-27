// SPDX-License-Identifier: GPL-2.0-only
// Diagnostic-only Linux stage. Keep the firmware's display mode and DMA
// untouched. Paint status in the existing reserved, mapped splash buffer.
#include <linux/init.h>
#include <linux/delay.h>
#include <linux/kernel.h>
#include <linux/kobject.h>
#include <linux/mm.h>
#include <linux/of.h>
#include <linux/reboot.h>
#include <linux/stacktrace.h>
#include <linux/module.h>
#include <linux/kallsyms.h>
#include <linux/ctype.h>
#include <linux/sysfs.h>
#include <linux/workqueue.h>
#include <asm/cacheflush.h>
#include <asm/memory.h>

#define WIDTH 1440u
#define HEIGHT 3040u
#define BASE_PA 0x9c400000UL
#define FRAME (WIDTH*HEIGHT*4)
#include "coral_glyphs.h"
#include "coral_touch_bus.h"

static uint32_t *panel;
static unsigned row;
static bool started;
static void heartbeat(struct work_struct *);
static DECLARE_DELAYED_WORK(pulse, heartbeat);

static void draw(const char *msg, unsigned color)
{
    unsigned y;
    if (!panel) return;
    if (row>=14) row=0;
    y=650+row++*146;
    fill(panel,0,y,WIDTH,146,DARK);
    label(panel,SIDE,y+20,9,color,msg);
    __flush_dcache_area(panel+y*WIDTH,146*WIDTH*4);
}

// Leave a clock below the last row while waiting for userspace. A frozen
// scanout used to be indistinguishable from a long firmware request.
static void heartbeat(struct work_struct *work)
{
    char stamp[20];
    unsigned int y=2740;
    if (!panel || READ_ONCE(started)) return;
    snprintf(stamp,sizeof(stamp),"BOOT %u S",jiffies_to_msecs(jiffies-INITIAL_JIFFIES)/1000);
    fill(panel,0,y,WIDTH,120,DARK);
    label(panel,SIDE,y,8,MUTED,stamp);
    __flush_dcache_area(panel+y*WIDTH,120*WIDTH*4);
    schedule_delayed_work(&pulse,HZ);
}

static ssize_t status_store(struct kobject *k, struct kobj_attribute *attr,
                            const char *buf, size_t count)
{
    char text[23];
    if (count==0 || count>22) return -EINVAL;
    WRITE_ONCE(started,true);
    memcpy(text,buf,count);
    text[count]=0;
    draw(text, !strncmp(text,"FAIL",4) ? AMBER : WHITE);
    return count;
}
static struct kobj_attribute relay_attr=__ATTR(coral_step,0200,NULL,status_store);

static int report_panic(struct notifier_block *nb, unsigned long e, void *data)
{
    unsigned long entries[14];
    struct stack_trace trace={.max_entries=ARRAY_SIZE(entries),.entries=entries};
    unsigned i,n;
    char line[KSYM_SYMBOL_LEN];
    const char *reason=data;
    WRITE_ONCE(started,true);
    row=0;
    draw("LINUX PANIC",AMBER);
    for (i=0;reason && i<66 && reason[i];i+=n) {
        for (n=0;n<22 && reason[i+n];n++) line[n]=toupper(reason[i+n]);
        line[n]=0;
        draw(line,WHITE);
    }
    save_stack_trace(&trace);
    for (i=3;i<trace.nr_entries && row<14;i++) {
        sprint_symbol_no_offset(line,entries[i]);
        line[22]=0;
        for (n=0;line[n];n++) line[n]=toupper(line[n]);
        draw(line,MUTED);
    }
    return NOTIFY_DONE;
}
static struct notifier_block panic_nb={.notifier_call=report_panic,.priority=100};

static bool prop(const char *node, const char *key, u32 value)
{
    struct device_node *np=of_find_node_by_path(node);
    u32 v;
    bool ok=np && !of_property_read_u32(np,key,&v) && v==value;
    of_node_put(np);
    return ok;
}

static int __init coral_panel_init(void)
{
    static const char mode[]="/soc/qcom,mdss_mdp@ae00000/qcom,mdss_dsi_s6e3hc2/qcom,mdss-dsi-display-timings/timing@0";
    struct device_node *np;
    unsigned long pa;
    u64 reg[2];
    const char *name;
    bool ok;
    np=of_find_node_by_path("/soc/qcom,msm-pcm-routing");
    ok=np && !of_property_read_string(np,"qcom,msm-pcm-config",&name) && !strcmp(name,"coral");
    of_node_put(np);
    if (!ok || !prop(mode,"qcom,mdss-dsi-panel-width",WIDTH) ||
        !prop(mode,"qcom,mdss-dsi-panel-height",HEIGHT)) return 0;
    np=of_find_node_by_path("/reserved-memory/cont_splash_region");
    ok=np && !of_property_read_u64_array(np,"reg",reg,2) &&
        reg[0]==BASE_PA && reg[1]==0x02400000 && !of_property_read_bool(np,"no-map");
    of_node_put(np);
    if (!ok) return 0;
    for (pa=BASE_PA;pa<BASE_PA+FRAME;pa+=PAGE_SIZE)
        if (!pfn_valid(pa>>PAGE_SHIFT) || !PageReserved(pfn_to_page(pa>>PAGE_SHIFT))) return 0;
    panel=__va(BASE_PA);
    fill(panel,0,0,WIDTH,HEIGHT,DARK);
    label(panel,SIDE,190,12,MINT,"HAKIOS / CORAL");
    label(panel,SIDE,365,20,WHITE,"RAM RELAY");
    __flush_dcache_area(panel,FRAME);
    draw("LINUX 4.14",MINT);
    if (coral_reserve_touch_bus()) draw("SE4 RESERVED",MINT);
    else draw("SE4 UNCHANGED",AMBER);
    if (strstr(saved_command_line,"skip_initramfs")) draw("SKIP INITRAMFS",AMBER);
    atomic_notifier_chain_register(&panic_notifier_list,&panic_nb);
    if (sysfs_create_file(kernel_kobj,&relay_attr.attr)) draw("NO STATUS FILE",AMBER);
    schedule_delayed_work(&pulse,HZ);
    return 0;
}
core_initcall(coral_panel_init);

static int __init panel_devices(void)
{
    draw("DRIVERS",MUTED);
    return 0;
}
device_initcall(panel_devices);

static int __init panel_late(void)
{
    draw("LATE INIT",MUTED);
    // Allow a complete scan before Linux releases unused boot resources.
    if (panel) msleep(100);
    return 0;
}
late_initcall_sync(panel_late);
