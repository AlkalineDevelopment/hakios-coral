// SPDX-License-Identifier: MIT
// Why was that frame late? Project Relish's slow-frame recorder
// (bsd/dev/sweet_hitch.c, 2026-12-24), adapted 2026-12-29: no sysctl, the
// Mac starts it and reads it over USB. See NOTICE.md and patch 0065.
// Every thread switch and wakeup goes into a ring per CPU while it is on. A
// frame that comes later than the limit after the one before is taken apart:
// what ran, what waited for a CPU or for whom, and the stacks of
// SpringBoard, backboardd and the busiest other program meanwhile. Only
// frames within 3 s of a touch count. Off, a switch costs a load.
// Lines, in microseconds:
//   H n at_ms gap touches samples gpu_busy gpu_mhz little_mhz big_mhz prime_mhz idle%
// CPUs 0 to 3 are the fast ones here: this phone starts on its physical CPU7.
//   C tid pid name cpu cpu_on_big waited_for_cpu blocked switches pri cpus
//   W tid pid name after blocked_for on woken_by_tid pid name
//   S pid name tid how count pc lr ret...        M pages    K kernel stacks
//   N tid name        P pid name slide header, then img LOAD PATH
//   Q pid parent name Z the kernel's memory         E pid, the end of an answer
#pragma once
#include <sys/errno.h>
#include <kern/kalloc.h>
#include <mach/mach_time.h>

static void hitch_clocks(uint32_t mhz[3])
{
    for (unsigned i=0;i<3;i++) mhz[i]=coral_osm_base ? coral_osm_requested(coral_osm_group(coral_osm_base,i)) : 0;
}
static uint32_t hitch_gpu_mhz(void)
{
    struct coral_gpu_view g={0};
    coral_gpu_view_copy(&g);
    return g.mhz;
}
struct coral_hev {                      /* osfmk/kern/sched_prim.c */
	uint64_t ts;
	uint32_t tid;
	int32_t pid;
	uint32_t arg;
	uint8_t kind, hint, pri, flag;
};
#define HEV_CPUS        8
#define HEV_RING        16384u          /* events a CPU, power of two: 384 KB each */
extern int coral_hitch_on;
extern struct coral_hev *coral_hitch_ring[HEV_CPUS];
extern uint32_t coral_hitch_head[HEV_CPUS], coral_hitch_mask;

#define USE_SLOTS       512             /* osfmk/kern/sched_prim.c, coral_use_switch() */
struct coral_use {
	uint32_t tid;
	int32_t pid;
	struct { uint64_t ticks, count[7]; } on[3];
};
extern struct coral_use *coral_use_table;
extern uint32_t coral_use_set;

extern task_t proc_task(proc_t);
extern uint64_t thread_tid(thread_t);
extern kern_return_t kernel_thread_start_priority(thread_continue_t, void *, integer_t, thread_t *);
extern int coral_hitch_stacks(task_t, uint32_t, uint64_t *, uint32_t *, char *, int, int);
extern int coral_hitch_images(task_t, uint64_t, uint64_t, char *, int);
extern void coral_hitch_task(task_t, uint64_t *, uint64_t *);
uint32_t coral_gpu_working(void);
extern int coral_hitch_blocked(task_t, uint32_t, char *, int);  /* osfmk/arm64/sweet_kstack.c */
extern void coral_hitch_kname(uint32_t, char *);
extern unsigned int vm_page_free_count, vm_page_free_wanted, vm_page_free_wanted_privileged, vm_page_free_target;
extern void coral_hitch_touch(void);
extern void coral_hitch_swap(uint64_t now);
#include <mach_debug/zone_info.h>
#include <mach/vm_statistics.h>
extern uint32_t vm_page_diagnose_estimate(void);
extern kern_return_t vm_page_diagnose(struct mach_memory_info *, unsigned int, uint64_t, bool);
extern unsigned int inuse_user_ptepages_count, inuse_kernel_ptepages_count, vm_page_wire_count;
extern void hakios_memory_line(char *, size_t);
extern uint32_t coral_ram_state(void);

#define LOG_BYTES       (4u << 20)
#define DEPTH           128
#define EVERY           10      /* ms: asked to record from less than this, every frame is sampled from its start */
#define STACKS          640
#define THREADS         128
#define WAITS           12
#define KTEXT           3000
#define VA_MASK         0x0000007fffffffffull
#define CACHE_LO        0x180000000ull
#define CACHE_HI        0x300000000ull

static struct { uint64_t from, to; } hq[16];
static uint32_t hq_put, hq_get;
static uint32_t h_ms = 25, h_swap_tid, h_touches, h_touches_at_swap;
static uint64_t h_last_swap, h_last_touch;
static uint64_t h_frames, h_late, h_kept, h_quiet, h_long, h_lost;
static int h_started, h_chan;
static lck_grp_t *h_grp;
static lck_mtx_t *h_lock;                       /* the log */
static char *h_log;
static uint32_t h_len;
static bool h_full;

struct hstack {
	uint64_t a[DEPTH];
	int pid;
	uint32_t tid, n;
	char how;
};
struct hthread {
	uint32_t tid, switches, tracked;
	int pid;
	uint64_t cpu, big, prime, runq, blocked;
	uint64_t off;                           /* blocked since (0: not known to be) */
	uint8_t hint, pri, cpus;
	bool seen, on;
};
struct hwait {
	uint32_t tid, by;
	int pid;
	uint64_t at, len;
	uint8_t hint;
};
static struct hstack *hs;
static uint32_t hs_n;
static struct hthread *ht;
static uint32_t ht_n;
static struct hwait hw[WAITS];
static uint32_t hw_n;
static uint64_t hs_gap;                         /* the frame the samples belong to */
static uint32_t hs_samples, hs_gpu, hs_mhz[4][2];
static uint32_t hs_free, hs_looks;              /* fewest free pages; how often the kernel stacks were taken */
static char hs_k[KTEXT];
static int hs_klen;
static int h_sb = -5, h_bb = -5, h_app = -5;
static uint64_t h_pids_at;
static int h_named[48];
static uint32_t h_nnamed;
static uint32_t h_run, h_knamed[8];             /* the recording; in which one a kernel thread's name was last written */

static uint32_t
us(uint64_t ticks)
{
	uint64_t ns = 0;
	absolutetime_to_nanoseconds(ticks, &ns);
	ns /= 1000;
	return ns > UINT32_MAX ? UINT32_MAX : (uint32_t)ns;
}

/* the touch thread: a finger came, moved or was there again */
void
coral_hitch_touch(void)
{
	h_last_touch = mach_absolute_time();
	h_touches++;
}

/* CoreAnimation's render thread, at every frame it hands over */
void
coral_hitch_swap(uint64_t now)
{
	if (!coral_hitch_on) {
		return;
	}
	const uint64_t last = h_last_swap;
	h_swap_tid = (uint32_t)thread_tid(current_thread());
	h_last_swap = now;
	h_frames++;
	if (last != 0 && now > last) {
		const uint32_t gap = us(now - last);
		if (gap >= h_ms * 1000u) {
			h_late++;
			if (gap > 2000000u) {
				h_long++;
			} else if (hq_put - __atomic_load_n(&hq_get, __ATOMIC_ACQUIRE) >= 16) {
				h_lost++;
			} else {
				hq[hq_put % 16].from = last;
				hq[hq_put % 16].to = now;
				__atomic_store_n(&hq_put, hq_put + 1, __ATOMIC_RELEASE);
				thread_wakeup((event_t)&h_chan);
			}
		}
	}
}

static void
h_wait_ms(uint32_t ms)
{
	uint64_t deadline;
	clock_interval_to_deadline(ms, NSEC_PER_MSEC, &deadline);
	assert_wait_deadline((event_t)&h_chan, THREAD_UNINT, deadline);
	thread_block(THREAD_CONTINUE_NULL);
}

static int
h_find(proc_t p, __unused void *arg)
{
	char name[32];
	proc_name(proc_pid(p), name, sizeof(name));
	if (strcmp(name, "SpringBoard") == 0) {
		h_sb = proc_pid(p);
	} else if (strcmp(name, "backboardd") == 0) {
		h_bb = proc_pid(p);
	}
	return PROC_RETURNED;
}

static task_t
h_task(int pid)
{
	proc_t p = pid > 0 ? proc_find(pid) : PROC_NULL;
	task_t t = TASK_NULL;
	if (p != PROC_NULL) {
		t = proc_task(p);
		if (t != TASK_NULL) {
			task_reference(t);
		}
		proc_rele(p);
	}
	return t;
}

/* ---- the log, under h_lock ---- */
static void __printflike(1, 2)
h_put(const char *f, ...)
{
	va_list ap;
	if (h_log == NULL || h_full) {
		return;
	}
	va_start(ap, f);
	int n = vsnprintf(h_log + h_len, LOG_BYTES - h_len, f, ap);
	va_end(ap);
	if (n < 0 || h_len + (uint32_t)n >= LOG_BYTES - 1) {
		h_log[h_len] = 0;
		h_full = true;
	} else {
		h_len += (uint32_t)n;
	}
}

static const char *
h_name(int pid, char *b, size_t n)
{
	if (pid < 0) {
		return "idle";
	}
	if (pid == 0) {
		return "kernel_task";
	}
	b[0] = 0;
	proc_name(pid, b, (int)n);
	if (b[0] == 0) {
		return "?";
	}
	for (char *c = b; *c; c++) {
		if (*c == ' ') {
			*c = '_';
		}
	}
	return b;
}

/* ---- the rings ---- */
struct hcur { uint32_t i, end; };

static uint64_t
h_ev(int cpu, uint32_t i, struct coral_hev *e)
{
	const struct coral_hev *s = &coral_hitch_ring[cpu][i & coral_hitch_mask];
	const uint64_t ts = __atomic_load_n(&s->ts, __ATOMIC_ACQUIRE);
	*e = *s;
	__atomic_thread_fence(__ATOMIC_ACQUIRE);
	return ts != 0 && __atomic_load_n(&s->ts, __ATOMIC_RELAXED) == ts ? ts : 0;
}

/* from the last switch at or before `from` (what was running then) to the newest event */
static struct hcur
h_open(int cpu, uint64_t from)
{
	struct hcur c;
	struct coral_hev e;
	c.end = __atomic_load_n(&coral_hitch_head[cpu], __ATOMIC_ACQUIRE);
	const uint32_t have = c.end < HEV_RING - 64 ? c.end : HEV_RING - 64;
	c.i = c.end;
	while (c.end - c.i < have) {
		c.i--;
		const uint64_t ts = h_ev(cpu, c.i, &e);
		if (ts != 0 && ts <= from && e.kind == 0) {
			break;
		}
	}
	return c;
}

static struct hthread *
h_thread(uint32_t tid, int pid)
{
	uint32_t i = (tid * 2654435761u) >> 25;         /* 7 bits */
	for (uint32_t k = 0; k < THREADS; k++, i = (i + 1) % THREADS) {
		if (ht[i].seen && ht[i].tid == tid) {
			return &ht[i];
		}
		if (!ht[i].seen) {
			if (ht_n >= THREADS - 1) {
				return NULL;
			}
			ht_n++;
			ht[i].seen = true;
			ht[i].tid = tid;
			ht[i].pid = pid;
			return &ht[i];
		}
	}
	return NULL;
}

static void
h_waited(const struct hthread *t, uint64_t at, uint64_t len, uint32_t by)
{
	uint32_t k = hw_n;
	if (us(len) < 2000) {
		return;
	}
	if (hw_n < WAITS) {
		hw_n++;
	} else {
		k = 0;
		for (uint32_t i = 1; i < WAITS; i++) {
			if (hw[i].len < hw[k].len) {
				k = i;
			}
		}
		if (hw[k].len >= len) {
			return;
		}
	}
	hw[k].tid = t->tid;
	hw[k].pid = t->pid;
	hw[k].by = by;
	hw[k].at = at;
	hw[k].len = len;
	hw[k].hint = t->hint;
}

/* Asked to record every frame: each stay of the busiest app's drawing thread on a processor and each time it is woken, in
 * the lines before its frame. "T" from, for so long, processor, priority, 1 if it went to sleep, on what, who came after
 * it there; "V" when, by. */
static uint32_t h_follow;
static bool h_tell;

/* everything that ran in [from, to): ht, hw. Returns the CPUs' idle time added up. */
static uint64_t
h_replay(uint64_t from, uint64_t to)
{
	struct hcur c[HEV_CPUS];
	struct coral_hev e[HEV_CPUS];
	uint64_t next[HEV_CPUS], since[HEV_CPUS], idle = 0;
	struct hthread *on[HEV_CPUS];
	bool isidle[HEV_CPUS];

	bzero(ht, THREADS * sizeof(*ht));
	ht_n = hw_n = 0;
	for (int cpu = 0; cpu < HEV_CPUS; cpu++) {
		on[cpu] = NULL;
		since[cpu] = from;
		isidle[cpu] = false;
		next[cpu] = 0;
		c[cpu].i = c[cpu].end = 0;
		if (coral_hitch_ring[cpu] != NULL) {
			c[cpu] = h_open(cpu, from);
		}
	}
	for (;;) {
		int b = -1;
		for (int cpu = 0; cpu < HEV_CPUS; cpu++) {
			while (next[cpu] == 0 && c[cpu].i != c[cpu].end) {
				next[cpu] = h_ev(cpu, c[cpu].i++, &e[cpu]);
			}
			if (next[cpu] != 0 && (b < 0 || next[cpu] < next[b])) {
				b = cpu;
			}
		}
		if (b < 0 || next[b] >= to) {
			break;
		}
		const struct coral_hev v = e[b];
		const uint64_t ts = next[b] > from ? next[b] : from;
		next[b] = 0;
		struct hthread *t = v.pid >= 0 ? h_thread(v.tid, v.pid) : NULL;
		if (v.kind == 1) {
			if (h_tell && v.tid == h_follow && v.ts > from) {
				struct hthread *w = NULL;
				for (uint32_t i = 0; i < THREADS && !v.flag; i++) {
					if (ht[i].seen && ht[i].tid == v.arg) {
						w = &ht[i];
						break;
					}
				}
				h_put("V %u %u %d\n", us(ts - from), v.flag ? 0 : v.arg, v.flag ? -2 : w != NULL ? w->pid : -1);
			}
			if (t != NULL && !t->on && v.ts > from) {
				/* blocked since it left a CPU, or since before the frame */
				const uint64_t off = t->off > from ? t->off : from;
				t->blocked += ts - off;
				if (t->pid == h_sb || t->pid == h_bb || t->pid == h_app) {
					h_waited(t, off, ts - off, v.flag ? 0 : v.arg);
				}
				t->off = 0;
			}
			continue;
		}
		/* a switch: the thread that was on this CPU is off it */
		struct hthread *o = on[b];
		if (o != NULL && h_tell && o->tid == h_follow) {
			h_put("T %u %u %d %u %u %u %u %d\n", us(since[b] - from), us(ts - since[b]), b, o->pri, v.flag, v.hint,
			    v.tid, v.pid);
		}
		if (o != NULL) {
			o->cpu += ts - since[b];
			o->big += b < 4 ? ts - since[b] : 0;
			o->prime += b == 0 ? ts - since[b] : 0;
			o->on = false;
			o->off = v.flag ? ts : 0;
			o->hint = v.flag ? v.hint : 0;
		} else if (isidle[b]) {
			idle += ts - since[b];
		}
		since[b] = ts;
		isidle[b] = v.pid < 0;
		on[b] = t;
		if (t != NULL) {
			t->on = true;
			t->off = 0;
			t->pri = v.pri;
			t->cpus |= (uint8_t)(1u << b);
			if (v.ts > from) {
				t->switches++;
				t->runq += MIN((uint64_t)v.arg, ts - from);
			}
		}
	}
	for (int cpu = 0; cpu < HEV_CPUS; cpu++) {
		if (on[cpu] != NULL) {
			on[cpu]->cpu += to - since[cpu];
			on[cpu]->big += cpu < 4 ? to - since[cpu] : 0;
			on[cpu]->prime += cpu == 0 ? to - since[cpu] : 0;
		} else if (isidle[cpu]) {
			idle += to - since[cpu];
		}
	}
	return idle;
}

/* the process that used the most CPU since `from`, but for the two that always matter and the kernel */
static int
h_busiest(uint64_t from, uint64_t to)
{
	uint64_t best = 0;
	int pid = -5;                   /* none: no process has it */
	(void)h_replay(from, to);
	for (uint32_t i = 0; i < THREADS; i++) {
		uint64_t sum = 0;
		if (!ht[i].seen || ht[i].pid <= 0 || ht[i].pid == h_sb || ht[i].pid == h_bb) {
			continue;
		}
		for (uint32_t k = 0; k < THREADS; k++) {
			sum += ht[k].seen && ht[k].pid == ht[i].pid ? ht[k].cpu : 0;
		}
		if (sum > best) {
			best = sum;
			pid = ht[i].pid;
		}
	}
	return pid;
}

/* ---- samples while a frame is late ---- */
static void
h_range(uint32_t k, uint32_t v)
{
	hs_mhz[k][0] = hs_samples == 0 ? v : MIN(hs_mhz[k][0], v);
	hs_mhz[k][1] = hs_samples == 0 ? v : MAX(hs_mhz[k][1], v);
}

static void
h_sample(uint64_t gap)
{
	static uint64_t st[8 * DEPTH];
	uint32_t tids[8], mhz[3];
	char how[8];
	if (gap != hs_gap) {
		hs_gap = gap;
		hs_n = hs_samples = hs_gpu = hs_looks = 0;
		hs_klen = 0;
		hs_k[0] = 0;
		hs_free = vm_page_free_count;
		if (h_ms >= EVERY || h_app <= 0) {              /* (a frame that has just begun has no busiest yet) */
			h_app = h_busiest(gap, mach_absolute_time());
		}
	}
	hitch_clocks(mhz);
	h_range(0, hitch_gpu_mhz());
	h_range(1, mhz[0]);
	h_range(2, mhz[1]);
	h_range(3, mhz[2]);
	hs_gpu += coral_gpu_working() != 0;
	hs_samples++;
	const int pids[3] = { h_bb, h_sb, h_app };
	hs_free = MIN(hs_free, vm_page_free_count);
	const uint32_t late = us(mach_absolute_time() - gap);
	const bool look = (hs_looks == 0 && late >= 60000) || (hs_looks == 1 && late >= 400000);
	hs_looks += look;
	for (int i = 0; i < 3; i++) {
		task_t t = h_task(pids[i]);
		if (t == TASK_NULL) {
			continue;
		}
		const int nt = coral_hitch_stacks(t, h_swap_tid, st, tids, how, 8, DEPTH);
		if (look && hs_klen < KTEXT - 100) {
			hs_klen += coral_hitch_blocked(t, h_swap_tid, hs_k + hs_klen, KTEXT - hs_klen);
		}
		task_deallocate(t);
		for (int k = 0; k < nt; k++) {
			uint64_t *a = st + k * DEPTH;
			uint32_t j;
			for (int d = 0; d < DEPTH; d++) {
				a[d] &= VA_MASK;
			}
			for (j = 0; j < hs_n; j++) {
				if (hs[j].tid == tids[k] && hs[j].how == how[k] && memcmp(hs[j].a, a, sizeof(hs[j].a)) == 0) {
					break;
				}
			}
			if (j == hs_n) {
				if (hs_n >= STACKS) {
					continue;
				}
				memcpy(hs[j].a, a, sizeof(hs[j].a));
				hs[j].pid = pids[i];
				hs[j].tid = tids[k];
				hs[j].how = how[k];
				hs[j].n = 0;
				hs_n++;
			}
			hs[j].n++;
		}
	}
}

static void
h_images(int pid)
{
	char nb[40];
	uint64_t slide = 0, mh = 0;
	for (uint32_t i = 0; i < h_nnamed; i++) {
		if (h_named[i] == pid) {
			return;
		}
	}
	task_t t = h_nnamed < sizeof(h_named) / sizeof(h_named[0]) ? h_task(pid) : TASK_NULL;
	if (t == TASK_NULL) {
		return;
	}
	h_named[h_nnamed++] = pid;
	const uint32_t cap = 24576;
	char *b = kalloc_data(cap, Z_WAITOK | Z_ZERO);
	if (b != NULL) {
		coral_hitch_task(t, &slide, &mh);
		(void)coral_hitch_images(t, CACHE_LO + slide, CACHE_HI + slide, b, (int)cap);
		h_put("P %d %s 0x%llx 0x%llx\n%s", pid, h_name(pid, nb, sizeof(nb)), slide, mh, b);
		kfree_data(b, cap);
	}
	task_deallocate(t);
}

static int
h_pid_of(uint32_t tid)
{
	for (uint32_t i = 0; i < THREADS; i++) {
		if (ht[i].seen && ht[i].tid == tid) {
			return ht[i].pid;
		}
	}
	return -2;
}

static void
h_kname(uint32_t tid)
{
	static uint32_t done[8];
	static uint32_t n;
	char b[MAXTHREADNAMESIZE];
	for (uint32_t i = 0; i < 8; i++) {
		if (done[i] == tid && h_len != 0 && h_knamed[i] == h_run) {
			return;
		}
	}
	done[n % 8] = tid;
	h_knamed[n++ % 8] = h_run;
	coral_hitch_kname(tid, b);
	b[sizeof(b) - 1] = 0;
	h_put("N %u %s\n", tid, b[0] ? b : "-");
}

static void
h_record(uint64_t from, uint64_t to)
{
	static uint32_t n;
	char nb[40], nb2[40];
	const uint32_t gap = us(to - from), touches = h_touches - h_touches_at_swap;
	h_touches_at_swap = h_touches;
	const bool sampled = hs_gap == from;
	if (!sampled || h_ms < EVERY) {
		h_app = h_busiest(from, to);
	}
	h_tell = h_ms < EVERY && h_follow != 0;
	if (h_tell) {
		lck_mtx_lock(h_lock);
	}
	const uint64_t idle = h_replay(from, to);
	if (h_tell) {
		lck_mtx_unlock(h_lock);
		h_tell = false;
	}
	uint64_t ui = 0, most = 0;
	for (uint32_t i = 0; i < THREADS; i++) {
		if (ht[i].seen && h_app > 0 && ht[i].pid == h_app && ht[i].cpu > most) {
			most = ht[i].cpu;
			h_follow = ht[i].tid;
		}
	}
	for (uint32_t i = 0; i < THREADS; i++) {
		if (ht[i].seen && (ht[i].pid == h_sb || ht[i].pid == h_bb || (h_app > 0 && ht[i].pid == h_app))) {
			ui += ht[i].cpu;
		}
	}
	const bool touched = h_last_touch >= from && touches != 0;
	if (!touched && ui * 4 < to - from) {
		h_quiet++;
		return;
	}
	h_kept++;
	lck_mtx_lock(h_lock);
	h_put("H %u %u %u %u %u %u %u-%u %u-%u %u-%u %u-%u %llu %u\n", ++n, us(from) / 1000, gap, touches, sampled ? hs_samples : 0,
	    sampled ? hs_gpu : 0, sampled ? hs_mhz[0][0] : 0, sampled ? hs_mhz[0][1] : 0, sampled ? hs_mhz[1][0] : 0,
	    sampled ? hs_mhz[1][1] : 0, sampled ? hs_mhz[2][0] : 0, sampled ? hs_mhz[2][1] : 0, sampled ? hs_mhz[3][0] : 0,
	    sampled ? hs_mhz[3][1] : 0, idle * 100 / ((to - from) * HEV_CPUS),
	    (coral_ram_state() & 4095) - 1);
	/* the watched processes' threads and the busiest others */
	for (int k = 0; k < 16; k++) {
		struct hthread *b = NULL;
		for (uint32_t i = 0; i < THREADS; i++) {
			if (ht[i].seen && !ht[i].tracked && ht[i].cpu != 0 && (b == NULL || ht[i].cpu > b->cpu)) {
				b = &ht[i];
			}
		}
		if (b == NULL || (us(b->cpu) < 200 && k >= 6)) {
			break;
		}
		b->tracked = 1;
		h_put("C %u %d %s %u %u %u %u %u %u %02x %u\n", b->tid, b->pid, h_name(b->pid, nb, sizeof(nb)), us(b->cpu), us(b->big),
		    us(b->runq), us(b->blocked), b->switches, b->pri, b->cpus, us(b->prime));
		if (b->pid == 0) {
			h_kname(b->tid);
		}
	}
	for (uint32_t i = 0; i < hw_n; i++) {
		const int by = hw[i].by ? h_pid_of(hw[i].by) : -2;
		h_put("W %u %d %s %u %u %u %u %d %s\n", hw[i].tid, hw[i].pid, h_name(hw[i].pid, nb, sizeof(nb)), us(hw[i].at - from),
		    us(hw[i].len), hw[i].hint, hw[i].by, by, by == -2 ? (hw[i].by ? "?" : "interrupt") : h_name(by, nb2, sizeof(nb2)));
		if (by == 0) {
			h_kname(hw[i].by);
		}
	}
	h_put("M %u %u %u %u %u\n", vm_page_free_count, vm_page_free_wanted, vm_page_free_wanted_privileged,
	    sampled ? hs_free : vm_page_free_count, vm_page_free_target);
	if (sampled) {
		h_put("%s", hs_k);
		/* in a frame that hangs hardly two samples are alike */
		for (int k = 0; k < (gap >= 100000 ? 300 : 14); k++) {
			struct hstack *b = NULL;
			for (uint32_t i = 0; i < hs_n; i++) {
				if (hs[i].n != 0 && (b == NULL || hs[i].n > b->n)) {
					b = &hs[i];
				}
			}
			if (b == NULL) {
				break;
			}
			h_put("S %d %s %u %c %u", b->pid, h_name(b->pid, nb, sizeof(nb)), b->tid, b->how, b->n);
			for (int d = 0; d < DEPTH && b->a[d] != 0; d++) {
				h_put(" %llx", b->a[d]);
			}
			h_put("\n");
			b->n = 0;
		}
		h_images(h_bb);
		h_images(h_sb);
		h_images(h_app);
	}
	lck_mtx_unlock(h_lock);
}

/* ---- a program that waits for good draws no frame: every thread's stack when the Mac asks ---- */
#define WAIT_THREADS    64
#define WAIT_DEPTH      40
static uint32_t h_stacks;                       /* 0, or 1 + the pid asked for (pid 0: the list of programs and the two of the screen) */

static int
h_list(proc_t p, __unused void *arg)
{
	char nb[40];
	const int pid = proc_pid(p);
	h_put("Q %d %d %s\n", pid, proc_ppid(p), h_name(pid, nb, sizeof(nb)));
	return PROC_RETURNED;
}

static void
h_all(int pid, uint64_t *st)
{
	uint32_t tids[WAIT_THREADS];
	char how[WAIT_THREADS], nb[40];
	task_t t = h_task(pid);
	if (t == TASK_NULL) {
		h_put("Q %d gone\n", pid);
		return;
	}
	const int nt = coral_hitch_stacks(t, UINT32_MAX, st, tids, how, WAIT_THREADS, WAIT_DEPTH);
	hs_klen = coral_hitch_blocked(t, UINT32_MAX, hs_k, KTEXT);
	task_deallocate(t);
	h_put("%s", hs_klen > 0 ? hs_k : "");
	hs_k[0] = 0;
	hs_klen = 0;
	for (int k = 0; k < nt; k++) {
		h_put("S %d %s %u %c 1", pid, h_name(pid, nb, sizeof(nb)), tids[k], how[k]);
		for (int d = 0; d < WAIT_DEPTH && (st[k * WAIT_DEPTH + d] & VA_MASK) != 0; d++) {
			h_put(" %llx", st[k * WAIT_DEPTH + d] & VA_MASK);
		}
		h_put("\n");
	}
	h_images(pid);
}

/* ---- where the kernel's own memory goes, by its own accounting (pid 65535) ---- */
#define H_MEMORY        65535
static void
h_memory(void)
{
	const unsigned n = vm_page_diagnose_estimate();
	mach_memory_info_t *info = kalloc_data(n * sizeof(*info), Z_WAITOK | Z_ZERO);
	char line[512];
	hakios_memory_line(line, sizeof(line));
	h_put("Z %s", line);
	h_put("Z page tables %u user and %u kernel pages, wired %u pages\n", inuse_user_ptepages_count, inuse_kernel_ptepages_count,
	    vm_page_wire_count);
	if (info != NULL && vm_page_diagnose(info, n, 0, false) == KERN_SUCCESS) {
		for (unsigned i = 0; i < n; i++) {
			if (info[i].size >= (1u << 20)) {
				h_put("Z %llu KB flags %llx tag %u site %llx %.*s\n", info[i].size >> 10, info[i].flags, info[i].tag,
				    (info[i].flags & VM_KERN_SITE_TYPE) == VM_KERN_SITE_KERNEL ? VM_KERNEL_UNSLIDE(info[i].site) : info[i].site,
				    (int)sizeof(info[i].name) - 1, info[i].name);
			}
		}
	}
	kfree_data(info, n * sizeof(*info));
}

static void
h_waiting(void)
{
	const int pid = (int)__atomic_exchange_n(&h_stacks, 0, __ATOMIC_ACQ_REL) - 1;
	uint64_t *st = pid < 0 ? NULL : kalloc_data(WAIT_THREADS * WAIT_DEPTH * sizeof(*st), Z_WAITOK | Z_ZERO);
	if (st == NULL) {
		return;
	}
	lck_mtx_lock(h_lock);
	if (pid == H_MEMORY) {
		h_memory();
	} else if (pid == 0) {
		h_len = 0;
		h_log[0] = 0;
		h_full = false;
		h_nnamed = 0;
		proc_iterate(PROC_ALLPROCLIST, h_find, NULL, NULL, NULL);
		proc_iterate(PROC_ALLPROCLIST, h_list, NULL, NULL, NULL);
		h_all(h_sb, st);
		h_all(h_bb, st);
	} else {
		h_all(pid, st);
	}
	h_put("E %d\n", pid);
	lck_mtx_unlock(h_lock);
	kfree_data(st, WAIT_THREADS * WAIT_DEPTH * sizeof(*st));
}

static void
h_thread_main(__unused void *arg, __unused wait_result_t wr)
{
	coral_quiet("coral: recorder");
	uint64_t near = 0, find = 0;
	nanoseconds_to_absolutetime(3000ull * NSEC_PER_MSEC, &near);
	nanoseconds_to_absolutetime(1000ull * NSEC_PER_MSEC, &find);
	for (;;) {
		h_waiting();
		if (!coral_hitch_on) {
			hq_get = hq_put;
			h_wait_ms(500);
			continue;
		}
		uint64_t now = mach_absolute_time();
		while (hq_get != __atomic_load_n(&hq_put, __ATOMIC_ACQUIRE)) {
			const uint64_t from = hq[hq_get % 16].from, to = hq[hq_get % 16].to;
			__atomic_store_n(&hq_get, hq_get + 1, __ATOMIC_RELEASE);
			if (from > h_last_touch && from - h_last_touch > near) {
				h_quiet++;              /* nobody was touching it */
			} else {
				h_record(from, to);
			}
		}
		if (h_pids_at == 0 || now - h_pids_at > find) {
			h_pids_at = now;                /* a respring gives them new pids */
			proc_iterate(PROC_ALLPROCLIST, h_find, NULL, NULL, NULL);
		}
		now = mach_absolute_time();
		const uint64_t last = h_last_swap, touch = h_last_touch;
		if (touch == 0 || (now > touch && now - touch > near)) {
			h_wait_ms(20);
			continue;
		}
		if (last != 0 && now > last) {
			const uint32_t late = us(now - last);
			if (late >= (h_ms < EVERY ? 500 : 15000) && late < 600000) {
				h_sample(last);
			}
			if (late < 15000) {
				/* no frame is late: touches from here on belong to the next one */
				if (hq_get == __atomic_load_n(&hq_put, __ATOMIC_ACQUIRE) && late < 4000) {
					h_touches_at_swap = h_touches;
				}
			}
		}
		h_wait_ms(h_ms < EVERY ? 1 : 2);
	}
}

static int
h_start(void)
{
	thread_t thread;
	if (h_started) {
		return 0;
	}
	h_grp = lck_grp_alloc_init("coral_hitch", LCK_GRP_ATTR_NULL);
	h_lock = lck_mtx_alloc_init(h_grp, LCK_ATTR_NULL);
	h_log = kalloc_data(LOG_BYTES, Z_WAITOK | Z_ZERO);
	hs = kalloc_data(STACKS * sizeof(*hs), Z_WAITOK | Z_ZERO);
	ht = kalloc_data(THREADS * sizeof(*ht), Z_WAITOK | Z_ZERO);
	if (h_log == NULL || hs == NULL || ht == NULL) {
		return ENOMEM;
	}
	coral_hitch_mask = HEV_RING - 1;
	for (int i = 0; i < HEV_CPUS; i++) {
		struct coral_hev *r = kalloc_data(HEV_RING * sizeof(struct coral_hev), Z_WAITOK | Z_ZERO);
		if (r == NULL) {
			return ENOMEM;
		}
		__atomic_store_n(&coral_hitch_ring[i], r, __ATOMIC_RELEASE);
	}
	/* above the apps and backboardd: it has to run while they keep every CPU busy */
	if (kernel_thread_start_priority(h_thread_main, NULL, 90, &thread) != KERN_SUCCESS) {
		return ENOMEM;
	}
	thread_deallocate(thread);
	h_started = 1;
	return 0;
}

// "U": a thread, a kind of core (0 small, 1 big, 2 the first), the microseconds
// it ran there, its cycles and six counts. The set is that of coral_use_switch().
static void
h_use(void)
{
	char nb[40];
	for (int n = 0; n < 40; n++) {
		uint64_t most = 0;
		int at = -1, kind = 0;
		for (int i = 0; i < USE_SLOTS; i++) {
			for (int k = 0; k < 3; k++) {
				if (coral_use_table[i].on[k].ticks > most) {
					most = coral_use_table[i].on[k].ticks;
					at = i;
					kind = k;
				}
			}
		}
		if (at < 0) {
			break;
		}
		struct coral_use *u = &coral_use_table[at];
		const uint64_t *c = u->on[kind].count;
		h_put("U %u %d %s %d %u %llu %llu %llu %llu %llu %llu %llu set %u\n", u->tid, u->pid, h_name(u->pid, nb, sizeof(nb)), kind,
		    us(most), c[0], c[1], c[2], c[3], c[4], c[5], c[6], coral_use_set & 255);
		u->on[kind].ticks = 0;
	}
}

// From the Mac: 0 stops, anything else is the limit in ms and starts anew.
static bool coral_hitch_control(unsigned ms)
{
	if (ms > 200) {
		return false;
	}
	if (ms == 0) {
		const bool was = coral_hitch_on != 0;
		coral_hitch_on = 0;
		if (was && coral_use_table != NULL) {
			IOSleep(5);                     /* a switch that is still being written */
			lck_mtx_lock(h_lock);
			h_use();
			lck_mtx_unlock(h_lock);
		}
		return true;
	}
	if (h_start() != 0) {
		return false;
	}
	coral_hitch_on = 0;
	lck_mtx_lock(h_lock);
	h_len = 0;
	h_log[0] = 0;
	h_full = false;
	h_nnamed = 0;
	h_run++;
	h_frames = h_late = h_kept = h_quiet = h_long = h_lost = 0;
	h_last_swap = 0;
	h_ms = ms;
	if (coral_use_table == NULL) {
		coral_use_table = kalloc_data(USE_SLOTS * sizeof(struct coral_use), Z_WAITOK | Z_ZERO);
	}
	if (coral_use_table != NULL) {
		IOSleep(5);
		bzero(coral_use_table, USE_SLOTS * sizeof(struct coral_use));
		/* an odd limit counts the waiting, an even one the wrong turns and the address walks */
		__atomic_store_n(&coral_use_set, ((coral_use_set >> 8) + 1) << 8 | !(ms & 1), __ATOMIC_RELEASE);
	}
	lck_mtx_unlock(h_lock);
	__atomic_store_n(&coral_hitch_on, 1, __ATOMIC_RELEASE);
	thread_wakeup((event_t)&h_chan);
	return true;
}
// 0: the programs, and the stacks of SpringBoard and backboardd. Else one
// program's, after what is there. The answer comes with the frames.
static bool coral_hitch_waiting(unsigned pid)
{
	if (h_start() != 0) {
		return false;
	}
	__atomic_store_n(&h_stacks, pid + 1, __ATOMIC_RELEASE);
	thread_wakeup((event_t)&h_chan);
	return true;
}
static unsigned coral_hitch_read(char *out, unsigned room, uint32_t from)
{
	unsigned n = 0;
	if (!h_started) {
		return 0;
	}
	lck_mtx_lock(h_lock);
	if (from == 0) {
		char line[200];
		int k = snprintf(line, sizeof(line), "hitch %s, limit %u ms; frames %llu, late %llu: recorded %llu, nothing going on %llu, "
		    "over 2 s %llu, lost %llu; log %u bytes%s\n", coral_hitch_on ? "on" : "off", h_ms, h_frames, h_late, h_kept,
		    h_quiet, h_long, h_lost, h_len, h_full ? " FULL" : "");
		for (; k > 0 && n < room && n < (unsigned)k && n < sizeof(line) - 1; n++) {
			out[n] = line[n];
		}
	} else {
		// The first answer is the line above. The Mac asks for the rest from 1.
		for (uint32_t at = from - 1; at < h_len && n < room; at++) {
			out[n++] = h_log[at];
		}
	}
	lck_mtx_unlock(h_lock);
	return n;
}
