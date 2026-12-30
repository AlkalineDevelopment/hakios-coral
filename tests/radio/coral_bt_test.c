/* What bluetoothd is told in place of the controller: whole answers, and long enough for its parsers. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../drivers/radio/bt_hci.h"

int
main(void)
{
	uint8_t event[300], command[5] = { BT_H4_COMMAND, 0, 0, 1, 0 };

	for (unsigned op = 0xfc00; op <= 0xffff; op++) {
		command[1] = (uint8_t)op;
		command[2] = (uint8_t)(op >> 8);
		for (unsigned sub = 0; sub < 256; sub++) {
			command[4] = (uint8_t)sub;
			memset(event, 0xa5, sizeof(event));
			const unsigned n = bt_answer_here(command, sizeof(command), BT_Q_DEFAULT, event, sizeof(event));

			assert(n >= 7 + coral_bt_vendor_bytes((uint16_t)op) && n == bt_h4_length(event, n));
			assert(event[1] == 0x0e && event[4] == command[1] && event[5] == command[2] && event[6] == 0);
			assert(event[n] == 0xa5);
			if (op == 0xfce9 || op == 0xfd23) {
				assert(n >= 8 + coral_bt_vendor_bytes((uint16_t)op) && event[7] == sub);
			}
		}
	}
	assert(coral_bt_vendor_bytes(0xfdda) == 4 && coral_bt_vendor_bytes(0x0c03) == 0);
	command[1] = 0x03;
	command[2] = 0x0c;
	command[3] = 0;
	assert(bt_answer_here(command, 4, BT_Q_DEFAULT, event, sizeof(event)) == 0);
	puts("PASS answers to bluetoothd");
	return 0;
}
