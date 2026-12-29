// SPDX-License-Identifier: MIT
// One writer, the normal phone sampler. Exit hooks only pin a published
// index. The shutdown path never walks processes, enters the VM or waits.
#pragma once
enum { CORAL_PAGES=128 };
struct coral_page {
    struct coral_bar_text text;
    unsigned sb;
};
static struct coral_page coral_pages[CORAL_PAGES+1];
static unsigned coral_page_latest,coral_page_sb,coral_page_pl;
static uint64_t coral_page_match;

static void coral_capture_exit(unsigned pid,bool spring)
{
    uint64_t v=__atomic_load_n(&coral_page_match,__ATOMIC_ACQUIRE);
    if (!pid || ((v>>(spring ? 8 : 25))&0x1ffff)!=pid) return;
    unsigned empty=0;
    __atomic_compare_exchange_n(spring ? &coral_page_sb : &coral_page_pl,&empty,
        (unsigned)v&255,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}

static void coral_flow_line(char line[32],const char *tag,const struct coral_flow_total *f)
{
    // Completed receives / kernel timeouts / other results. Longest in ms.
    snprintf(line,32,"%s %u/%u/%u M%u",tag,f->calls,f->timeouts,f->other,f->max_ms);
}

static uint64_t coral_kernel_line(char line[32],const char *name,const struct coral_charge *v)
{
    const uint64_t *k=v->kernel;
    uint64_t total=k[CORAL_EMU_K]+k[CORAL_SVC_K]+k[CORAL_VM_K]+k[CORAL_OTHER_K];
    if (total) snprintf(line,32,"%s E%u S%u V%u O%u",name,
        coral_core_pct(k[CORAL_EMU_K],total),coral_core_pct(k[CORAL_SVC_K],total),
        coral_core_pct(k[CORAL_VM_K],total),coral_core_pct(k[CORAL_OTHER_K],total));
    else snprintf(line,32,"%s --",name);
    return total;
}

// The regular SB row below the stack remains a short interval. The
// main thread's scheduler and user/system clocks cover the whole window.
// Cause shares and event rates cover only the labelled sample seconds.
static void coral_budget_lines(char (*rows)[32],const struct coral_charge_view *v)
{
    uint64_t ns=0,sample_ns=0,dt=v->elapsed;
    absolutetime_to_nanoseconds(dt,&ns);
    absolutetime_to_nanoseconds(v->sampled,&sample_ns);
    if (ns<NSEC_PER_SEC || sample_ns<NSEC_PER_MSEC) return;
    coral_kernel_line(rows[9],"SBK",&v->process);
    uint64_t mt=coral_kernel_line(rows[10],"MTK",&v->main);
    snprintf(rows[8],32,"CPU %uS SAMPLE %uS",(unsigned)(ns/NSEC_PER_SEC),
        (unsigned)(sample_ns/NSEC_PER_SEC));
    uint64_t ran=v->user+v->system;
    if (ran>dt+dt/100) {
        snprintf(rows[11],32,"MAIN SAMPLE SKEW");
    } else {
        if (ran>dt) ran=dt;
        unsigned u=coral_core_pct(v->user,dt),k=coral_core_pct(v->system,dt);
        // The scheduler timer and CPU snapshots are read independently.
        // Do not attribute an inconsistent sample to a blocked thread.
        if (v->have_ready && v->ready<=dt+dt/100 && ran<=v->ready+dt/100) {
            uint64_t ready=MIN(dt,MAX(ran,v->ready));
            snprintf(rows[11],32,"MAIN U%u K%u R%u W%u",u,k,
                coral_core_pct(ready-ran,dt),coral_core_pct(dt-ready,dt));
        } else snprintf(rows[11],32,"MAIN U%u K%u R-- W--",u,k);
    }
    uint64_t on=v->main.user+mt;
    if (mt<=v->system && v->main.user<=v->user && on && ran>on) {
        snprintf(rows[12],32,"MT K ON%u OFF%u",coral_core_pct(mt,on),
            coral_core_pct(v->system-mt,v->user+v->system-on));
    } else snprintf(rows[12],32,"MT K ON-- OFF--");
    uint64_t ms=sample_ns/NSEC_PER_MSEC;
    snprintf(rows[13],32,"EMU K/S SB%u MT%u",(unsigned)(v->process.handled/ms),
        (unsigned)(v->main.handled/ms));
}

static void coral_history_collect(const struct coral_bar_sample *s,unsigned pl)
{
    static unsigned next;
    do {
        next=next%CORAL_PAGES+1;
    } while (next==__atomic_load_n(&coral_page_sb,__ATOMIC_ACQUIRE) ||
             next==__atomic_load_n(&coral_page_pl,__ATOMIC_ACQUIRE));
    struct coral_page *page=&coral_pages[next];
    struct coral_bar_text *t=&page->text;
    const struct coral_server_report *r=&s->servers;
    memset(t,0,sizeof(*t));
    page->sb=s->sb;
    t->extended=true;
    t->worker=true;
    char (*a)[32]=t->row,(*b)[32]=t->services;
    unsigned var=__atomic_load_n(&coral_var_bits,__ATOMIC_ACQUIRE);
    const struct coral_server_rate *ls=&r->task[CORAL_LS];
    struct coral_flow_total flow[FLOW_COUNT];
    coral_flow_read(flow);
#ifdef CORAL_WD_TRIAL
    snprintf(a[0],32,"TRACE %uS %s F%u",s->seconds,
             s->seen&CORAL_WD_OBSERVED ? "WD SEEN" :
             s->seen&CORAL_WD_VOLATILE ? "WD TRIAL" : "WD ?",s->swaps);
#else
    snprintf(a[0],32,"TRACE %uS WD%u F%u",s->seconds,s->beats,s->swaps);
#endif
    snprintf(a[1],32,"SB%u BB%u %uS F%u",s->sb,s->bb,s->seconds,s->swaps);
    if (var) snprintf(a[2],32,"V%u%u%u%u DM%u PL%u X%u",(var>>6)&3,(var>>4)&3,
                      (var>>2)&3,var&3,s->dm,pl,s->exits);
    else snprintf(a[2],32,"VAR -- DM%u PL%u",s->dm,pl);
    snprintf(a[3],32,"OPEN A%u E%u F%u",r->apps,r->extensions,
             __atomic_load_n(&coral_distinct[2],__ATOMIC_RELAXED));
    snprintf(a[4],32,"DB O%u P%u M%u D%u",__atomic_load_n(&coral_ls_reads,__ATOMIC_RELAXED),
             __atomic_load_n(&coral_ls_early,__ATOMIC_RELAXED),
             __atomic_load_n(&coral_ls_absent,__ATOMIC_RELAXED),
             __atomic_load_n(&coral_ls_removed,__ATOMIC_RELAXED));
    snprintf(a[5],32,"SAVE %u MI%u IX%u E%u",r->renames,__atomic_load_n(&coral_ls_mi,__ATOMIC_RELAXED),
             __atomic_load_n(&coral_ls_ix,__ATOMIC_RELAXED),r->save_errors);
    if (ls->valid) snprintf(a[6],32,"LS%u U%u K%u MI%u",ls->pid,ls->user,ls->cpu-ls->user,r->task[CORAL_MI].pid);
    else snprintf(a[6],32,"LS%u -- MI%u",ls->pid,r->task[CORAL_MI].pid);
    char who[7]={0};
    coral_peer_label(coral_top.pid,who);
    snprintf(a[7],32,"TOP %s%u U%u K%u",who,coral_top.pid,coral_top.user,coral_top.cpu-coral_top.user);
    const struct coral_focus *lock=&coral_install_wait;
    if (lock->lock_thread) {
        snprintf(a[8],32,"UL %s T%u O%u",coral_install_role==CORAL_WRAPPER ? "PL" :
            coral_install_role==CORAL_MI ? "MI" : "IX",lock->lock_thread,lock->owner);
        char remaining[16]="--";
        if (lock->remaining!=UINT32_MAX) snprintf(remaining,sizeof(remaining),"%u",lock->remaining);
        snprintf(a[9],32,"OP%u W%uS D%s N%u",lock->operation,lock->lock_age,remaining,coral_install_tick);
    } else {
        coral_wait_line(a[8],r,CORAL_MI,"MI");
        coral_wait_line(a[9],r,CORAL_IX,"IX");
    }
    coral_flow_line(a[10],"MI LS",&flow[FLOW_MI_LS]);
    coral_flow_line(a[11],"IX LS",&flow[FLOW_IX_LS]);
    coral_flow_line(a[12],"PL MI",&flow[FLOW_PL_MI]);
    coral_flow_line(a[13],"PL IX",&flow[FLOW_PL_IX]);
    // Give installation the complete page while a wrapper is running.
    // A single earlier install or a parked installd must not hide the
    // CPU totals for the rest of startup.
    bool install=r->task[CORAL_MI].pid || r->task[CORAL_IX].pid ||
        lock->lock_thread || flow[FLOW_MI_LS].calls || flow[FLOW_IX_LS].calls ||
        flow[FLOW_PL_MI].calls || flow[FLOW_PL_IX].calls;
    if (!pl && (!install || coral_tick%3!=1))
        coral_budget_lines(a,&coral_sb_budget);
    snprintf(b[0],32,"XB%u PK%u IX%u B%u",r->task[CORAL_SPLASH].pid,r->task[CORAL_PASS].pid,
             r->task[CORAL_IX].pid,__atomic_load_n(&coral_bundles_seen,__ATOMIC_RELAXED));
    coral_flow_line(b[1],"PL XB",&flow[FLOW_PL_XB]);
    coral_flow_line(b[2],"PL PK",&flow[FLOW_PL_PK]);
    coral_flow_line(b[3],"PL SB",&flow[FLOW_PL_SB]);
    coral_flow_line(b[4],"SB BB",&flow[FLOW_SB_BB]);
    // The four rows above concern a running wrapper. Without one, show what
    // the emulator does each second and what the rewritten cache has cost.
    static struct coral_emu_sample emulated;
    struct coral_emu_sample emu;
    coral_emu_read(emu.total);
    absolutetime_to_nanoseconds(mach_absolute_time(),&emu.ns);
    char kinds[3][32];
    coral_emu_rows(kinds,&emulated,&emu);
    if (!pl) {
        bool on;
        unsigned groups;
        uint64_t words,ticks;
        coral_dsu_rewrites(&on,&groups,&words,&ticks);
        coral_rewrite_row(b[0],on,groups,words,ticks);
        for (unsigned i=0;i<3;i++) memcpy(b[1+i],kinds[i],sizeof(kinds[i]));
    }
    const struct coral_focus *main=&coral_focus_now[CORAL_SPRING];
    const struct coral_launch_sample *m=&coral_launch_copy;
    if (s->sb && coral_launch_sample_pid==s->sb && m->index) {
        snprintf(b[5],32,"MAIN %X Q%u N%u E%u A%u",m->flags,m->turns,m->index,m->error,coral_launch_age);
        if (strlen(b[5])>25)
            snprintf(b[5],32,"MAIN %X Q%u N%u E%u",m->flags,m->turns,m->index,m->error);
        if (main->main_seen==2) snprintf(b[6],32,"H%u C%u P%u W%uS",main->main_hint,main->main_code,
                                        main->main_peer,main->main_age);
        else snprintf(b[6],32,"MAIN %s T%u",main->main_seen ? "RUN" : "--",m->main_tid);
        for (unsigned i=0;i<m->frames && i<CORAL_LAUNCH_DEPTH;i+=3)
            snprintf(b[7+i/3],32,"%u%08X%08X%08X",i/3,m->word[i],m->word[i+1],m->word[i+2]);
    } else snprintf(b[5],32,"MAIN NO SAMPLE");
    if (!b[7][0]) {
        coral_wait_line(b[7],r,CORAL_SPLASH,"XB");
        coral_wait_line(b[8],r,CORAL_PASS,"PK");
        coral_wait_line(b[9],r,CORAL_IX,"IX");
        coral_wait_line(b[10],r,CORAL_LS,"LS");
        coral_wait_line(b[11],r,CORAL_MI,"MI");
        coral_wait_line(b[12],r,CORAL_MIGRATOR,"DM");
    }
    coral_wait_line(b[13],r,CORAL_SPRING,"SB");
    coral_wait_line(b[14],r,CORAL_BKS,"BB");
    coral_wait_line(b[15],r,CORAL_WRAPPER,"PL");
    snprintf(b[16],32,"SB U%u K%u XB%u PK%u",coral_sb_cost.user,coral_sb_cost.cpu-coral_sb_cost.user,
             r->task[CORAL_SPLASH].cpu,r->task[CORAL_PASS].cpu);
    for (unsigned i=0;i<CORAL_BAR_ROWS+CORAL_BAR_DETAILS;i++) {
        char *row=i<CORAL_BAR_ROWS ? a[i] : b[i-CORAL_BAR_ROWS];
        if (strlen(row)>25) memcpy(row,"COUNT OVERFLOW",sizeof("COUNT OVERFLOW"));
    }
    __atomic_store_n(&coral_page_match,next|((uint64_t)s->sb<<8)|((uint64_t)pl<<25),__ATOMIC_RELEASE);
    __atomic_store_n(&coral_page_latest,next,__ATOMIC_RELEASE);
}

// The first visible row begins below the camera crop. Leave a gap for
// the same bar geometry used by the live overlay. Keep its existing font.
static void coral_history_draw(volatile uint32_t *fb,unsigned index,const char *title)
{
    if (!index || index>CORAL_PAGES) return;
    const struct coral_bar_text *t=&coral_pages[index].text;
    fill(fb,0,0,WIDTH,HEIGHT,DARK);
    for (unsigned i=1;i<CORAL_BAR_ROWS;i++)
        label(fb,SIDE,376+80*i+(i>=7 ? 24 : 0),8,i==1 || i==3 || i==7 ? MINT : WHITE,t->row[i]);
    label(fb,SIDE,1545,8,AMBER,title);
    for (unsigned i=0;i<CORAL_BAR_DETAILS;i++)
        label(fb,SIDE,1640+80*i,8,i==0 || i==5 ? MINT : WHITE,t->services[i]);
}
