// SPDX-License-Identifier: MIT
// Coral: HakiOS's driver for another Bluetooth part has this name in the kernel's
// list of files. It wants the older sys/board/bt.h and is never started here.
void hakios_bt_wcn6750_init(void);
void hakios_bt_wcn6750_quiesce(void);
void hakios_bt_wcn6750_init(void) { }
void hakios_bt_wcn6750_quiesce(void) { }
