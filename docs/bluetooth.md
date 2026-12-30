# Bluetooth

Status on 2026-12-29 (run 180): iOS's own bluetoothd runs on the phone's WCN3990 and hears 57 devices in the first ten
seconds. The switch in Settings works, and a TV was found (run 179). Pairing and sound are not tested.

The driver is iPadOS-nabu's (`drivers/radio/bt_uart.c`, `bt_host.c`). What this phone and iOS 27.2.1 needed on top:

| What | Where | Why |
|---|---|---|
| The wiring: serial engine 13, pins 43 to 46, no enable pin | `coral_bt.h` | As in Google's device tree. The rails are those of Wi-Fi, so Bluetooth comes first and Wi-Fi waits. |
| 3000000 baud before the firmware | `bt_uart.c`, `cherokee_start()` | 1.5 seconds in place of 25. bluetoothd has to find a working part at once, or SpringBoard waits for it ([a start that hung](dsu.md)). The slow way is the second attempt. |
| An answer in BlueTool's place | `user/bluetooth.c` | bluetoothd wants BlueTool to load the firmware, which the kernel has done. |
| Answers of the right length | `coral_bt_vendor.h` | bluetoothd stops itself when an answer to a vendor command is shorter than it reads. The lengths come from its parsers and belong to this version of iOS. |
| The sub-number in two answers | `bt_hci.h` | 0xfce9 and 0xfd23 are paired by it. |
| The search translated | `coral_bt_scan.h` | 0xfe37 and 0xfe29 become 0x2041 and 0x2042. Without it no Low Energy device is found. |

Other commands of Apple's chips are answered with zeros and do nothing: filters in the controller, zones, antenna and
power settings. The log has one line per kind ("command … answered here"). If something is missing in use, look there
first. `coral_bt=0` keeps the part off, `coral_bt=-1` only looks at the wiring.

"heard so far" in the log counts devices without naming them.
