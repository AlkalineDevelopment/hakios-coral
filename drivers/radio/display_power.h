// SPDX-License-Identifier: APSL-2.0
// Coral: the donor saves power by looking less often while the display is dark.
// That needs its own display driver. Here everything runs at the lit pace.
#pragma once
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <stdbool.h>
#include <stdint.h>

#define HAKIOS_WAKE_WIFI 0
static inline bool hakios_display_dark(void) { return false; }
static inline void hakios_sleep_note_wake(uint32_t reason) { (void)reason; }
static inline void
hakios_display_sleep_ms(uint32_t ms)
{
	assert_wait_timeout((event_t)&hakios_display_sleep_ms, THREAD_UNINT, ms, NSEC_PER_MSEC);
	thread_block(THREAD_CONTINUE_NULL);
}

// Sound does not play over these parts yet, and the display's darkness is not told.
static inline bool hakios_audio_busy(void) { return false; }
static inline bool hakios_audio_idle_dark(void) { return false; }
static inline void hakios_audio_activity(void) { }
static inline void hakios_audio_idle_sleep_ms(uint32_t ms) { hakios_display_sleep_ms(ms); }
