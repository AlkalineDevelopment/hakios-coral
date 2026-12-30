// SPDX-License-Identifier: APSL-2.0
// Included by mpss.c after the steps. The satellite receiver, which is a part of the
// modem: its location service (QMI LOC, HakiOS's loc.c) for iOS's gpsd. It works in
// the modem's low power mode. From HakiOS's mpss.c (af2c2899), with changes:
// a thread of its own, the time from the phone's clock, and the position for gpsd
// and root alone. No position is ever in the log.
#pragma once
#include <sys/board/loc.h>
#include <sys/kauth.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#include <sys/time.h>

SYSCTL_DECL(_kern_hakios);

#define GNSS_LINGER_US  (60ull * 1000 * 1000)   // locationd asks for sessions shorter than a cold start
#define GNSS_LAB_US     (15ull * 60 * 1000 * 1000)

static LCK_MTX_DECLARE(gnss_lock, &mpss_lock_group);
static struct hakios_loc_client loc;
static bool loc_opened;
static volatile bool gnss_wanted, gnss_poke;
static volatile uint64_t gnss_linger_until, gnss_lab_until;
static struct hakios_loc_state gnss_seen;       // for the readers, under gnss_lock
static struct hakios_gnss_hint gnss_hint_position, gnss_hint_time;
static bool gnss_hint_position_pending, gnss_hint_time_pending;

// The whole part of a float that is not negative, given as its bits.
static uint32_t
float_bits_whole(uint32_t bits)
{
	const int exponent = (int)((bits >> 23) & 0xff) - 127;
	const uint32_t mantissa = (bits & 0x7fffff) | 0x800000;

	if ((bits & 0x80000000u) || exponent < 0) {
		return 0;
	}
	return exponent > 30 ? UINT32_MAX : exponent >= 23 ? mantissa << (exponent - 23) : mantissa >> (23 - exponent);
}

// From the link's thread.
static void
gnss_changed(__unused void *context, const struct hakios_loc_state *s)
{
	static struct { int32_t engine, error, mode, position, time; uint32_t sky, tracked, reports; bool fix; } told = {
		.engine = -1, .mode = -1, .position = -1, .time = -1 };
	const struct hakios_loc_sky *k = &s->sky;

	lck_mtx_lock(&gnss_lock);
	gnss_seen = *s;
	lck_mtx_unlock(&gnss_lock);
	if (s->engine != told.engine) {
		told.engine = s->engine;
		tell("gnss: the receiver is %s\n", s->engine == 1 ? "ON" : s->engine == 2 ? "off" : "?");
	}
	if (s->last_error != told.error) {
		told.error = s->last_error;
		tell("gnss: a request was refused: QMI error %d\n", s->last_error);
	}
	if (s->mode_status != told.mode || s->position_status != told.position || s->time_status != told.time) {
		told.mode = s->mode_status;
		told.position = s->position_status;
		told.time = s->time_status;
		tell("gnss: alone without a server: %d, rough position: %d, time: %d (0 taken, -1 not told)\n", told.mode,
		    told.position, told.time);
	}
	if (s->sky_reports != told.sky && (s->sky_reports <= 3 || s->sky_reports % 15 == 0 ||
	    (k->tracked != 0) != (told.tracked != 0))) {
		told.sky = s->sky_reports;
		told.tracked = k->tracked;
		tell("gnss: sky %u: %u satellites listed, %u heard, %u tracked, the best %u dB-Hz; GPS %u, Galileo %u, GLONASS %u, "
		    "BeiDou %u, QZSS %u, SBAS %u (%u bytes)\n", s->sky_reports, k->listed, k->heard, k->tracked,
		    float_bits_whole(k->best_snr), k->by_system[1], k->by_system[2], k->by_system[5],
		    k->by_system[6] + k->by_system[4], k->by_system[7], k->by_system[3], s->sky_tlv_size);
	}
	if (s->reports != told.reports && (s->reports <= 3 || s->reports % 30 == 0 || (s->fix.valid != 0) != told.fix)) {
		told.reports = s->reports;
		told.fix = s->fix.valid != 0;
		tell("gnss: report %u: %s, to %u m, %u satellites, status %u, technology %#x (%u with a position)\n", s->reports,
		    told.fix ? "A POSITION" : "no position", told.fix ? float_bits_whole(s->fix.hacc) : 0, s->fix.satellites,
		    s->fix.session_status, s->technology, s->fixes);
	}
}

// The phone's clock, once it was set from the network. A receiver that knows the time finds its satellites sooner.
static bool
gnss_clock(struct hakios_gnss_hint *hint)
{
	struct timeval now;

	microtime(&now);
	if (now.tv_sec < 1796083200) {                  // 2026-12-01, iOS 27.2.1 is younger: not set yet
		return false;
	}
	*hint = (struct hakios_gnss_hint){ .version = 1, .kind = HAKIOS_GNSS_HINT_TIME, .unc_ms = 10000,
		.utc_ms = (int64_t)now.tv_sec * 1000 + now.tv_usec / 1000 };
	return true;
}

static void
gnss_advance(void)
{
	struct hakios_gnss_hint position, time;
	bool give_position, give_time;
	const uint64_t now = now_us();
	const bool wanted = gnss_wanted || now < gnss_linger_until || now < gnss_lab_until;

	lck_mtx_lock(&gnss_lock);
	position = gnss_hint_position;
	time = gnss_hint_time;
	give_position = gnss_hint_position_pending;
	give_time = gnss_hint_time_pending;
	gnss_hint_position_pending = gnss_hint_time_pending = false;
	lck_mtx_unlock(&gnss_lock);
	if (wanted && !loc.running && !give_time) {
		give_time = gnss_clock(&time);
	}
	if (give_time) {
		tell("gnss: the time is given, to %u ms: %s\n", time.unc_ms,
		    hakios_loc_client_hint(&loc, &time) == 0 ? "sent" : "NOT SENT");
	}
	if (give_position) {
		tell("gnss: a rough position is given, to %u m: %s\n", float_bits_whole(position.hacc),
		    hakios_loc_client_hint(&loc, &position) == 0 ? "sent" : "NOT SENT");
	}
	if (wanted && !loc.running) {
		tell("gnss: a session begins: %s\n", hakios_loc_client_start(&loc) == 0 ? "asked for" : "NOT SENT");
	} else if (!wanted && loc.running) {
		(void)hakios_loc_client_stop(&loc);
		tell("gnss: the session ends\n");
	}
}

static void
gnss_thread(__unused void *parameter, __unused wait_result_t result)
{
	for (;;) {
		// Only with a modem that is up for good and quiet.
		const bool up = dsp_started && link_runs && dms_quiet && !modem_gave_up && wcn3990_sta.published;

		if (up && !loc_opened) {
			loc_opened = hakios_loc_client_open(&loc, &qrtr_ops, gnss_changed, NULL) == 0;
			if (!loc_opened) {
				tell("gnss: no port for the location service\n");
				break;
			}
		} else if (!up && loc_opened) {
			hakios_loc_client_close(&loc);
			loc_opened = false;
		}
		if (loc_opened && loc.connected) {
			gnss_advance();
		}
		for (unsigned ms = 0; ms < 1000 && !gnss_poke; ms += 50) {
			sleep_ms(50);
		}
		gnss_poke = false;
	}
	thread_terminate(current_thread());
}

static void
gnss_start(void)
{
	thread_t thread;

	if (kernel_thread_start(gnss_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_set_thread_name(thread, "gnss");
		thread_deallocate(thread);
	}
}

// For the lab, over the cable: a session without iOS, for a quarter of an hour at most.
static void
gnss_lab(bool on)
{
	gnss_lab_until = on ? now_us() + GNSS_LAB_US : 0;
	gnss_poke = true;
	tell("gnss: asked for over the cable: %s\n", on ? "on" : "off");
}

// The position is for iOS's own service, which knows who may have it.
static bool
gnss_may(void)
{
	char name[MAXCOMLEN + 1] = "";

	if (kauth_cred_issuser(kauth_cred_get())) {
		return true;
	}
	proc_selfname(name, sizeof(name));
	return strcmp(name, "gpsd") == 0;
}

static int
sysctl_gnss SYSCTL_HANDLER_ARGS
{
	struct hakios_gnss_fix fix;

#pragma unused(oidp, arg1, arg2)
	if (!gnss_may()) {
		return EPERM;
	}
	if (!loc_opened || !loc.connected) {
		return ENODEV;
	}
	lck_mtx_lock(&gnss_lock);
	fix = gnss_seen.fix;
	lck_mtx_unlock(&gnss_lock);
	fix.version = 2;
	return SYSCTL_OUT(req, &fix, sizeof(fix));
}

static int
sysctl_gnss_run SYSCTL_HANDLER_ARGS
{
	int value = gnss_wanted;

#pragma unused(arg1, arg2)
	if (!gnss_may()) {
		return EPERM;
	}
	const int error = sysctl_handle_int(oidp, &value, 0, req);

	if (error != 0 || req->newptr == USER_ADDR_NULL) {
		return error;
	}
	if (gnss_wanted && value == 0) {
		gnss_linger_until = now_us() + GNSS_LINGER_US;
	}
	gnss_wanted = value != 0;
	gnss_poke = true;
	return 0;
}

static int
sysctl_gnss_inject SYSCTL_HANDLER_ARGS
{
	struct hakios_gnss_hint hint;

#pragma unused(oidp, arg1, arg2)
	if (!gnss_may()) {
		return EPERM;
	}
	if (req->newptr == USER_ADDR_NULL || req->newlen != sizeof(hint)) {
		return EINVAL;
	}
	const int error = SYSCTL_IN(req, &hint, sizeof(hint));

	if (error != 0) {
		return error;
	}
	if (hint.version != 1 || (hint.kind != HAKIOS_GNSS_HINT_POSITION && hint.kind != HAKIOS_GNSS_HINT_TIME)) {
		return EINVAL;
	}
	lck_mtx_lock(&gnss_lock);
	if (hint.kind == HAKIOS_GNSS_HINT_POSITION) {
		gnss_hint_position = hint;
		gnss_hint_position_pending = true;
	} else {
		gnss_hint_time = hint;
		gnss_hint_time_pending = true;
	}
	lck_mtx_unlock(&gnss_lock);
	gnss_poke = true;
	return 0;
}

SYSCTL_PROC(_kern_hakios, OID_AUTO, gnss, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED | CTLFLAG_ANYBODY, NULL, 0,
    sysctl_gnss, "S,hakios_gnss_fix", "the last satellite position (struct hakios_gnss_fix, version 2), for gpsd");
SYSCTL_PROC(_kern_hakios, OID_AUTO, gnss_run, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED | CTLFLAG_ANYBODY, NULL, 0,
    sysctl_gnss_run, "I", "1: gpsd wants a session");
SYSCTL_PROC(_kern_hakios, OID_AUTO, gnss_inject, CTLTYPE_OPAQUE | CTLFLAG_WR | CTLFLAG_LOCKED | CTLFLAG_ANYBODY, NULL, 0,
    sysctl_gnss_inject, "S,hakios_gnss_hint", "a rough position or the time (struct hakios_gnss_hint, version 1)");
