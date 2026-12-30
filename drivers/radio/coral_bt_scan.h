/*
 * The search for Low Energy devices. bluetoothd starts it with two commands of Broadcom's chips in Apple's phones,
 * _BCM_OlympicLESetScanParametersMultiCore (0xfe37) and _BCM_OlympicLESetScanEnable (0xfe29). Answered in place of the
 * part, nothing ever searched (run 179: classic devices only). Here they become the standard's own:
 *
 *   0xfe37  own address, policy, radio modes, cores, priority, and for each mode: type, interval, window, most of it
 *   0x2041  own address, policy, radio modes, and for each mode: type, interval, window
 *   0xfe29  on, filter repeats, two more, cores, two times
 *   0x2042  on, filter repeats, duration, period
 *
 * The standard refuses new parameters during a search. Then it is stopped, changed and started again, and bluetoothd
 * hears once, in the end. Data alone: the caller sends, and holds its lock.
 */
#ifndef CORAL_BT_SCAN_H
#define CORAL_BT_SCAN_H

#define CORAL_SCAN_PARAMS       0xfe37u
#define CORAL_SCAN_ENABLE       0xfe29u
#define CORAL_SCAN_COMMAND      12u     /* the longest that is made here */

struct coral_scan {
	bool on, wanted, repeats_filtered, known;       /* the part searches; it is to; as asked; parameters were given */
	uint8_t params[8];                              /* 0x2041's, for the 1M mode */
	uint16_t asked, sent;                           /* bluetoothd's command; ours that is on its way; 0: none */
	uint8_t status;                                 /* the first that was not 0 */
	bool new_params;
};

static inline unsigned
coral_scan_make(uint8_t *out, uint16_t opcode, const uint8_t *data, unsigned n)
{
	out[0] = 1;
	out[1] = (uint8_t)opcode;
	out[2] = (uint8_t)(opcode >> 8);
	out[3] = (uint8_t)n;
	memcpy(out + 4, data, n);
	return 4 + n;
}

/* The next command for the part, into OUT (CORAL_SCAN_COMMAND bytes): its length, or 0 when all is said. */
static inline unsigned
coral_scan_next(struct coral_scan *s, uint8_t *out)
{
	uint8_t enable[6] = { 0 };

	if (s->asked == 0) {
		return 0;
	}
	if (s->new_params && !s->on) {
		s->new_params = false;
		s->sent = 0x2041;
		return coral_scan_make(out, s->sent, s->params, sizeof(s->params));
	}
	if (s->on != s->wanted || s->new_params) {
		enable[0] = !s->on;
		enable[1] = enable[0] && s->repeats_filtered;
		s->sent = 0x2042;
		return coral_scan_make(out, s->sent, enable, sizeof(enable));
	}
	s->sent = 0;
	return 0;
}

/* A command of bluetoothd's. True: coral_scan_next() says what follows. False: not one of the two, or nothing to do. */
static inline bool
coral_scan_asked(struct coral_scan *s, const uint8_t *c, unsigned n)
{
	const uint16_t opcode = n >= 4 && c[0] == 1 ? (uint16_t)(c[1] | c[2] << 8) : 0;

	if (opcode == 0x0c03) {                         /* a reset ends every search */
		memset(s, 0, sizeof(*s));
		return false;
	}
	if (s->asked != 0 || n != 4u + (n >= 4 ? c[3] : 0)) {
		return false;
	}
	if (opcode == CORAL_SCAN_PARAMS && n >= 4 + 5 + 5 && (c[6] & 1)) {
		unsigned interval = c[10] | (unsigned)c[11] << 8, window = c[12] | (unsigned)c[13] << 8;

		if (window == 0 && n >= 4 + 5 + 7) {
			window = c[14] | (unsigned)c[15] << 8;
		}
		interval = interval < 4 ? 4 : interval;
		window = window < 4 ? 4 : window > interval ? interval : window;
		s->params[0] = c[4] & 3;
		s->params[1] = c[5] & 3;
		s->params[2] = 1;                       /* the 1M mode, which every device starts in */
		s->params[3] = c[9] & 1;
		s->params[4] = (uint8_t)interval;
		s->params[5] = (uint8_t)(interval >> 8);
		s->params[6] = (uint8_t)window;
		s->params[7] = (uint8_t)(window >> 8);
		s->new_params = s->known = true;
	} else if (opcode == CORAL_SCAN_ENABLE && n >= 4 + 2) {
		if (c[4] != 0 && !s->known) {
			return false;
		}
		s->wanted = c[4] != 0;
		s->repeats_filtered = c[5] != 0;
	} else {
		return false;
	}
	/* It is so already: the plain answer will do, and there would be no other. */
	if (s->on == s->wanted && !s->new_params) {
		return false;
	}
	s->asked = opcode;
	s->status = 0;
	return true;
}

/*
 * A packet from the part. 0: not about this. 1: ours, not for bluetoothd, ask coral_scan_next() again. 2: the last one,
 * and the packet now is the answer to what bluetoothd asked.
 */
static inline int
coral_scan_answer(struct coral_scan *s, uint8_t *p, unsigned n)
{
	if (s->sent == 0 || n < 7 || p[0] != 4 || p[1] != 0x0e || (p[4] | p[5] << 8) != s->sent) {
		return 0;
	}
	if (p[6] != 0) {
		if (s->status == 0) {
			s->status = p[6];
		}
		s->wanted = s->on && s->sent == 0x2042 ? s->on : false; /* no second try, and no circle */
		s->new_params = false;
	} else if (s->sent == 0x2042) {
		s->on = !s->on;
	}
	s->sent = 0;
	if (s->on != s->wanted || s->new_params) {
		return 1;
	}
	p[2] = 4;
	p[4] = (uint8_t)s->asked;
	p[5] = (uint8_t)(s->asked >> 8);
	p[6] = s->status;
	s->asked = 0;
	return 2;
}

#endif
