// SPDX-License-Identifier: APSL-2.0
// Included by mpss.c after the router. Asks the modem's device management service
// for low power, which is what airplane mode does to the cellular side: without a
// SIM it would look for any network to camp on. Wi-Fi and GPS do not need it.
// From HakiOS's mpss.c (af2c2899), where it asks the modem to go online instead.
#pragma once
#define QMI_DMS                 2
#define DMS_SET_OPERATING_MODE  0x002e
#define DMS_GET_OPERATING_MODE  0x002d
#define DMS_LOW_POWER           1

static struct hakios_qrtr_port *dms_port;
static volatile uint32_t dms_node, dms_port_number, dms_answers, dms_result, dms_mode;
static uint16_t dms_transaction, dms_waited;
static bool dms_quiet;                  // the modem says that it is in a low power mode

static void
dms_receive(__unused void *context, uint32_t node, uint32_t port, const void *data, size_t length)
{
	const uint8_t *m = data;
	uint32_t result = ~0u, mode = ~0u;

	if (length < 7 || m[0] != 2 || node != dms_node || port != dms_port_number) {
		return;
	}
	for (size_t at = 7; at + 3 <= length;) {
		const uint16_t size = (uint16_t)(m[at + 1] | m[at + 2] << 8);

		if (at + 3 + size > length) {
			return;
		}
		if (m[at] == 2 && size == 4) {
			result = (uint32_t)(m[at + 3] | m[at + 4] << 8);
			result |= (uint32_t)(m[at + 5] | m[at + 6] << 8) << 16;
		} else if (m[at] == 1 && size >= 1) {
			mode = m[at + 3];
		}
		at += 3 + size;
	}
	// A late answer to an earlier question is not the answer to this one.
	if ((uint16_t)(m[1] | m[2] << 8) != dms_transaction || (m[3] | m[4] << 8) != dms_waited) {
		return;
	}
	dms_result = result;
	dms_mode = mode;
	os_atomic_inc(&dms_answers, release);
}

static void
dms_server(__unused void *context, bool arrived, uint32_t service, __unused uint32_t version, __unused uint32_t instance,
    uint32_t node, uint32_t port)
{
	if (service != QMI_DMS) {
		return;
	}
	if (arrived) {
		dms_node = node;
		dms_port_number = port;
	} else if (node == dms_node && port == dms_port_number) {
		dms_node = dms_port_number = 0;
	}
}

static bool
dms_ask(uint16_t message, const uint8_t *body, uint16_t bytes)
{
	uint8_t request[16] = { 0 };
	const uint32_t before = os_atomic_load(&dms_answers, acquire);

	if (dms_port == NULL || dms_port_number == 0 || bytes > sizeof(request) - 7) {
		return false;
	}
	dms_waited = message;
	dms_transaction = (uint16_t)(dms_transaction + 1 == 0 ? 1 : dms_transaction + 1);
	request[1] = (uint8_t)dms_transaction;
	request[2] = (uint8_t)(dms_transaction >> 8);
	request[3] = (uint8_t)message;
	request[4] = (uint8_t)(message >> 8);
	request[5] = (uint8_t)bytes;
	memcpy(request + 7, body, bytes);
	if (qrtr_send(dms_port, dms_node, dms_port_number, request, 7u + bytes) != 0) {
		return false;
	}
	for (unsigned ms = 0; ms < 3000; ms++) {
		if (os_atomic_load(&dms_answers, acquire) != before) {
			return dms_result == 0;
		}
		sleep_ms(1);
	}
	dms_result = ~0u;
	return false;
}

/* 1 low power, 6 low power kept over a restart, 7 low power by mode only (libqmi's names) */
static bool
dms_is_quiet(void)
{
	return dms_ask(DMS_GET_OPERATING_MODE, NULL, 0) && (dms_mode == 1 || dms_mode == 6 || dms_mode == 7);
}

/*
 * True once the modem itself reads back a low power mode. The service comes some
 * seconds after the start, and refuses a change while the modem still settles.
 */
static bool
dms_low_power(void)
{
	static const uint8_t body[4] = { 1, 1, 0, DMS_LOW_POWER };
	const uint64_t began = now_us();

	dms_quiet = false;
	dms_port = qrtr_open(dms_receive, dms_server, NULL);
	if (dms_port == NULL || qrtr_lookup(dms_port, QMI_DMS, 0, 0) != 0) {
		tell("modem: no way to ask for low power\n");
		return false;
	}
	while (now_us() - began < 20 * 1000000ull && !dms_quiet && !modem_gave_up) {
		if (dms_port_number == 0) {
			sleep_ms(20);
			continue;
		}
		dms_quiet = dms_is_quiet();
		if (dms_quiet) {
			break;
		}
		const uint32_t mode = dms_mode;

		tell("modem: operating mode %d, asked for low power: %s (%#x)\n", (int)mode,
		    dms_ask(DMS_SET_OPERATING_MODE, body, sizeof(body)) ? "taken" : "not taken", dms_result);
		dms_quiet = dms_is_quiet();
		if (!dms_quiet) {
			sleep_ms(500);
		}
	}
	tell("modem: %s after %llu ms (mode %d)\n", dms_quiet ? "IN LOW POWER, the cellular side is off the air" :
	    "NOT IN LOW POWER", (now_us() - began) / 1000, (int)dms_mode);
	return dms_quiet;
}
