// SPDX-License-Identifier: APSL-2.0
// The last step of the sensor guard. Included by coral_startup.h before the
// samplers. Callers are kernel threads or the guard's own thread call. All of
// them may block and none holds a spin lock. Never use this from an interrupt.
#pragma once
enum { CORAL_GUARD_SHOW=2, CORAL_METAL_SHOW=20 };   // seconds
static unsigned coral_guard_show=CORAL_GUARD_SHOW;
static thread_call_t coral_guard_call;
static char coral_guard_text[24];
static const char *coral_guard_reason;
static bool coral_guard_begun;
bool coral_startup_end(bool timer, const char *log, const struct coral_return_info *info);

struct coral_guard_state {
    unsigned mark;              // governor*10 + cable
    uint64_t temperature,battery,skin;
    unsigned fcc,lmh;
    bool worker;                // the governor stopped before the samples did
};

// Name the first input that failed. Same codes as the live console rows.
static void coral_guard_label(char out[24],const struct coral_guard_state *s)
{
    unsigned count=coral_tsens_count(s->temperature);
    if (s->fcc>>24) snprintf(out,24,"GUARD FCC E%u",s->fcc>>24);
    else if (s->battery>>56) snprintf(out,24,"GUARD BAT E%u D%u",(unsigned)(s->battery>>56),
                                      (unsigned)(s->battery>>24)&65535);
    else if (s->skin>>60) snprintf(out,24,"GUARD SKIN E%u",(unsigned)(s->skin>>60));
    else if (count!=28) snprintf(out,24,"GUARD TSENS %u/28",count);
    else if (s->lmh>CORAL_LMH_READY) snprintf(out,24,"GUARD LMH E%u",s->lmh);
    else if (s->worker && s->mark) snprintf(out,24,"GUARD NO GOVERNOR G%uU%u",s->mark/10%10,s->mark%10);
    else snprintf(out,24,"%s",s->worker ? "GUARD NO GOVERNOR" : "GUARD NO SAMPLES");
}

static void coral_guard_fire(__unused thread_call_param_t a,__unused thread_call_param_t b)
{
    psci_system_reset();
}

// Show the terminal report, then reset. A second thread call resets on time
// even if drawing never returns. If the panel is not available, reset now.
static void coral_guard_reset(const char *text)
{
    bool first=!__atomic_exchange_n(&coral_guard_begun,true,__ATOMIC_ACQ_REL);
    bool shown=!first;
    if (first && coral_guard_call) {
        uint64_t deadline;
        clock_interval_to_deadline(coral_guard_show,NSEC_PER_SEC,&deadline);
        thread_call_enter_delayed(coral_guard_call,deadline);
        snprintf(coral_guard_text,sizeof(coral_guard_text),"%s",text);
        __atomic_store_n(&coral_guard_reason,coral_guard_text,__ATOMIC_RELEASE);
        // coral_panel_finish gives up at once if a frame is being copied.
        for (unsigned i=0;i<50 && __atomic_load_n(&coral_panel_users,__ATOMIC_ACQUIRE);i++)
            delay_for_interval(1,NSEC_PER_MSEC);
        shown=coral_startup_end(false,NULL,NULL);
    }
    if (shown) delay_for_interval(coral_guard_show,NSEC_PER_SEC);
    psci_system_reset();
}

#if CORAL_GPU && !CORAL_METAL_FALLBACK
// From the exit path of a process or a thread of the GPU's client, so the
// report is drawn by a thread of its own.
static const char *coral_metal_why;
static void coral_metal_worker(__unused void *arg,__unused wait_result_t r)
{
    char text[24];
    snprintf(text,sizeof(text),"METAL %s",coral_metal_why);
    coral_guard_show=CORAL_METAL_SHOW;          // Nothing is hot. Leave time to read it
    coral_guard_reset(text);
    thread_terminate(current_thread());
}
void coral_metal_lost(const char *why);
void coral_metal_lost(const char *why)
{
    thread_t t;
    coral_metal_why=why;
    if (kernel_thread_start(coral_metal_worker,NULL,&t)==KERN_SUCCESS) thread_deallocate(t);
}
#endif
