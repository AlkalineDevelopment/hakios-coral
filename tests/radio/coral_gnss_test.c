/* Host test: HakiOS's reader of the location service, and what goes to the receiver. Run on the kernel's own file. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "loc.c"

struct hakios_qrtr_port { int none; };
static struct hakios_qrtr_port port;
static uint16_t sent[8];
static unsigned count;
static hakios_qrtr_receive_t receive;
static hakios_qrtr_server_t server;

static struct hakios_qrtr_port *open_port(hakios_qrtr_receive_t r, hakios_qrtr_server_t s, void *c) { (void)c; receive = r; server = s; return &port; }
static int lookup(struct hakios_qrtr_port *p, uint32_t s, uint32_t v, uint32_t i) { (void)p; (void)v; (void)i; assert(s == 16); return 0; }
static void close_port(struct hakios_qrtr_port *p) { (void)p; }
static int
send_frame(struct hakios_qrtr_port *p, uint32_t node, uint32_t to, const void *data, size_t n)
{
	const uint8_t *m = data;

	(void)p;
	assert(node == 0 && to == 87 && n >= 7 && m[0] == 0 && (size_t)(m[5] | m[6] << 8) == n - 7);
	for (size_t at = 7; at < n; at += 3u + (m[at + 1] | m[at + 2] << 8)) {
		assert(at + 3 <= n);
	}
	sent[count++ % 8] = (uint16_t)(m[3] | m[4] << 8);
	return 0;
}
static const struct hakios_qrtr_ops ops = { .open = open_port, .send = send_frame, .lookup = lookup, .close = close_port };

static size_t
tlv(uint8_t *f, size_t at, uint8_t type, const void *value, uint16_t size)
{
	f[at] = type;
	f[at + 1] = (uint8_t)size;
	f[at + 2] = (uint8_t)(size >> 8);
	memcpy(f + at + 3, value, size);
	f[5] = (uint8_t)(at + 3 + size - 7);
	f[6] = (uint8_t)((at + 3 + size - 7) >> 8);
	return at + 3 + size;
}

int
main(void)
{
	struct hakios_loc_client c;
	const uint32_t good = 0, satellites = 1, cell = 2;
	const double lat = 10.5, lon = -20.25;
	const float to = 12.5f;
	uint8_t f[256] = { 4, 0, 0, 0x24, 0 };
	size_t n = 7;

	assert(hakios_loc_client_open(&c, &ops, NULL, NULL) == 0 && hakios_loc_client_start(&c) != 0);
	server(&c, true, 16, 2, 0, 0, 87);
	assert(c.connected && hakios_loc_client_start(&c) == 0 && c.running);
	assert(count == 3 && sent[0] == 0x21 && sent[1] == 0x4a && sent[2] == 0x22);
	n = tlv(f, n, 0x01, &good, 4);
	n = tlv(f, n, 0x10, &lat, 8);
	n = tlv(f, n, 0x11, &lon, 8);
	n = tlv(f, n, 0x12, &to, 4);
	const size_t technology = n;
	n = tlv(f, n, 0x23, &satellites, 4);
	receive(&c, 0, 87, f, n);
	assert(c.state.reports == 1 && c.state.fix.valid && memcmp(&c.state.fix.lat, &lat, 8) == 0);
	receive(&c, 0, 88, f, n);                       /* another port is not the service */
	assert(c.state.reports == 1);
	(void)tlv(f, technology, 0x23, &cell, 4);       /* a cell's guess is no satellite position */
	receive(&c, 0, 87, f, n);
	assert(c.state.reports == 2 && !c.state.fix.valid);
	for (size_t cut = 0; cut < n; cut++) {          /* cut short: nothing taken, nothing read past it */
		uint8_t part[256];

		memcpy(part + sizeof(part) - cut, f, cut);
		assert(hakios_loc_apply(&c.state, part + sizeof(part) - cut, cut) <= 0);
	}
	assert(hakios_loc_client_stop(&c) == 0 && !c.running && !c.state.fix.valid);
	server(&c, false, 16, 2, 0, 0, 87);
	assert(!c.connected);
	puts("PASS the location service");
	return 0;
}
