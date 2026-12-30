/*
 * How many bytes bluetoothd of iOS 27.2.1 (24B156) reads from the answer to a command of Broadcom's or Apple's own
 * controllers, after the status. It stops itself if one is missing (run 177: 0xfdda). Read from the checks of its
 * parsers, the longest where a command has several. The answers are zeros: none of the features, nothing counted.
 */
#ifndef CORAL_BT_VENDOR_H
#define CORAL_BT_VENDOR_H

static const struct { uint16_t opcode; uint8_t bytes; } coral_bt_vendor[] = {
	{ 0xfc48, 3 }, { 0xfc61, 3 }, { 0xfce2, 16 }, { 0xfce9, 5 }, { 0xfd23, 1 }, { 0xfd3a, 1 }, { 0xfd48, 1 },
	{ 0xfd5d, 16 }, { 0xfd97, 1 }, { 0xfd9c, 128 }, { 0xfda4, 16 }, { 0xfdb5, 1 }, { 0xfdd0, 141 },
	{ 0xfdda, 4 }, { 0xfde1, 1 }, { 0xfdf0, 197 }, { 0xfdf6, 5 }, { 0xfdf9, 1 }, { 0xfdfc, 4 }, { 0xfe01, 3 },
	{ 0xfe08, 3 }, { 0xfe0a, 6 }, { 0xfe10, 16 }, { 0xfe2c, 5 }, { 0xfe35, 2 }, { 0xfe3b, 212 },
	{ 0xfe5a, 170 }, { 0xfe5d, 12 }, { 0xfe61, 20 }, { 0xfe6e, 4 }, { 0xfe76, 8 }, { 0xfe8c, 1 },
	{ 0xfe8d, 1 }, { 0xfe9e, 1 }, { 0xfea1, 5 }, { 0xfeae, 8 }, { 0xfeb3, 1 }, { 0xff0c, 5 }, { 0xff3c, 13 },
	{ 0xff3d, 1 }, { 0xff78, 12 }, { 0xff7f, 10 }, { 0xffa3, 4 }, { 0xffa4, 6 }, { 0xffe6, 56 },
	{ 0xfff2, 2 }, { 0xfff8, 16 },
};

static inline unsigned
coral_bt_vendor_bytes(uint16_t opcode)
{
	for (unsigned i = 0; i < sizeof(coral_bt_vendor) / sizeof(coral_bt_vendor[0]); i++) {
		if (coral_bt_vendor[i].opcode == opcode) {
			return coral_bt_vendor[i].bytes;
		}
	}
	return 0;
}

#endif
