/* Host test: bluetoothd's search as the standard's, against a part that refuses what the standard refuses. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../drivers/radio/coral_bt_scan.h"

static bool searching;
static uint8_t params[8], refuse;
static unsigned commands;

/* What bluetoothd hears: the status, or -1 when the command is not one of the two. */
static int
ask(struct coral_scan *s, const uint8_t *c, unsigned n, uint16_t opcode)
{
	uint8_t out[CORAL_SCAN_COMMAND], event[7];
	unsigned length;

	if (!coral_scan_asked(s, c, n)) {
		return -1;
	}
	commands = 0;
	while ((length = coral_scan_next(s, out)) != 0) {
		const unsigned op = out[1] | out[2] << 8;
		uint8_t status = refuse;

		assert(++commands <= 3 && length == 4u + out[3] && length <= sizeof(out));
		if (status == 0 && op == 0x2041) {
			assert(length == 12);
			status = searching ? 0x0c : 0;
			if (status == 0) {
				memcpy(params, out + 4, sizeof(params));
			}
		} else if (status == 0) {
			assert(op == 0x2042 && length == 10);
			searching = out[4] != 0;
		}
		memcpy(event, (uint8_t[]){ 4, 0x0e, 4, 1, out[1], out[2], status }, sizeof(event));
		const int more = coral_scan_answer(s, event, sizeof(event));

		assert(more != 0);
		if (more == 2) {
			assert((event[4] | event[5] << 8) == opcode && s->asked == 0 && s->sent == 0);
			assert(coral_scan_next(s, out) == 0);
			return event[6];
		}
	}
	assert(!"no answer for bluetoothd");
	return -2;
}

int
main(void)
{
	struct coral_scan s = { 0 };
	uint8_t p[] = { 1, 0x37, 0xfe, 12, 1, 0, 1, 7, 1, 1, 0x60, 0, 0x30, 0, 0x30, 0 };
	uint8_t on[] = { 1, 0x29, 0xfe, 9, 1, 1, 0, 0, 3, 0, 0, 0, 0 }, off[sizeof(on)];
	const uint8_t reset[] = { 1, 3, 0x0c, 0 }, other[] = { 1, 1, 0x10, 0 };
	uint8_t event[] = { 4, 0x0e, 4, 1, 0x42, 0x20, 0 };

	memcpy(off, on, sizeof(on));
	off[4] = off[5] = 0;
	assert(ask(&s, on, sizeof(on), 0xfe29) == -1);                  /* nothing known yet: the plain answer */
	assert(ask(&s, p, sizeof(p), 0xfe37) == 0 && commands == 1 && !searching);
	assert(memcmp(params, (uint8_t[]){ 1, 0, 1, 1, 0x60, 0, 0x30, 0 }, 8) == 0);
	assert(ask(&s, on, sizeof(on), 0xfe29) == 0 && commands == 1 && searching);
	assert(ask(&s, on, sizeof(on), 0xfe29) == -1 && s.on && s.asked == 0);  /* again: nothing to do */
	p[12] = 0x60;
	assert(ask(&s, p, sizeof(p), 0xfe37) == 0 && commands == 3 && searching && params[6] == 0x60);
	p[12] = 0;                                                      /* no window: the most of it */
	assert(ask(&s, p, sizeof(p), 0xfe37) == 0 && params[6] == 0x30);
	p[12] = 0xff;                                                   /* never longer than the interval */
	assert(ask(&s, p, sizeof(p), 0xfe37) == 0 && params[6] == 0x60);
	assert(ask(&s, off, sizeof(off), 0xfe29) == 0 && commands == 1 && !searching);
	assert(ask(&s, off, sizeof(off), 0xfe29) == -1 && s.asked == 0);
	refuse = 0x12;
	assert(ask(&s, p, sizeof(p), 0xfe37) == 0x12 && ask(&s, on, sizeof(on), 0xfe29) == 0x12);
	refuse = 0;
	assert(ask(&s, p, sizeof(p), 0xfe37) == 0 && ask(&s, on, sizeof(on), 0xfe29) == 0 && searching);
	assert(!coral_scan_asked(&s, other, sizeof(other)) && coral_scan_answer(&s, event, sizeof(event)) == 0 && s.on);
	assert(!coral_scan_asked(&s, reset, sizeof(reset)) && !s.on && !s.known);
	for (unsigned n = 0; n < sizeof(p); n++) {                      /* cut short: not ours, and nothing read past it */
		uint8_t cut[sizeof(p)];

		memcpy(cut + sizeof(p) - n, p, n);
		assert(!coral_scan_asked(&s, cut + sizeof(p) - n, n));
	}
	puts("PASS the search");
	return 0;
}
