# Testing the Pixel 4 XL buttons

The volume rocker spans two peripherals. The PM8150 power-on block reports power and volume down on bits 0 and 1. GPIO6 reports volume up as an active-low input. The [live tree checks](../loader/layout.c) require those key assignments, SID 0, the expected arbiter addresses and execution environment 0 before the button profile starts XNU. The board file supplies no PMIC write channels.

The kernel includes HakiOS's polling driver. The standalone key test and verified physical UFS startup both pass `buttons=1 buttons_steps=5`. It sends read requests through the SPMI observer, checks the peripheral IDs and GPIO mode, then debounces the levels. The default XNU test leaves the driver inactive. See the Linux [arbiter](https://github.com/torvalds/linux/blob/master/drivers/spmi/spmi-pmic-arb.c), [PON driver](https://github.com/torvalds/linux/blob/master/drivers/input/misc/pm8941-pwrkey.c) and [GPIO driver](https://github.com/torvalds/linux/blob/master/drivers/pinctrl/qcom/pinctrl-spmi-gpio.c) for the hardware interfaces.

## Reading the screen

* **Ready** requires three usable inputs, each seen released, polling active, an open queue and successful reads with no reported bus errors.
* **Held** and **seen** come from actual down and up records read by PID 1 from `/dev/hakios-touch`. The count includes each edge. **Tested** requires a complete pair for every button, all released, and agreement with the kernel's press history.
* **Reads** counts successful observer transfers. **Stage** is 1 for arbiter mapping, 2 for channel discovery, 3 for identification, 4 for configuration checks and 5 for active polling. **Input err** reports an errno, 1000 plus an invalid byte count or 10000 plus 100 times the unexpected event type plus its key code.
* The first frame is the APFS and child process result. The key display follows after five seconds and shares the same 45-second reset deadline. An idle device must still return to Android.

The [kernel patch](../patches/0003-read-button-state.patch) honors nonblocking reads and publishes one atomic read-only integer at `kern.hakios.button_state`. Bits 0–2, 3–5, 6–8 and 9–11 report usable, live, down and previously pressed in lock/up/down order. Bits 12–14 hold the stage, bit 15 marks any failed transfer, and bits 16–30 count successful transfers up to 32767.

## Mac and local Docker

Build the [direct profile and local QEMU](direct.md) first. Re-run the QEMU build when its fixtures change. These commands do not access USB.

```sh
bash lab/buttons.sh
bash lab/arm64.sh buttons
python3 tools/bootimg.py --kind buttons
bash lab/verify.sh buttons
bash lab/phone-vm.sh buttons denied --quick
bash lab/phone-vm.sh buttons idle --quick
bash lab/phone-vm.sh buttons keys
```

The [QEMU fixture](../tests/pmic.inc) maps two synthetic observer channels. It rejects commands outside the small set of expected register reads. It can deny both channels, leave all levels idle or change one input at a time. These inputs pass through the kernel driver, devfs, PID 1 and IOSurface. The VM test decodes stage, read count and event count from the displayed pixels and checks memory guards. A press in QEMU establishes the software path only. No simulated input code is linked into the phone image.

## Hardware outcome

[Runs 14 and 15](hardware.md) used the same temporary image. Run 14 established an idle baseline. During run 15 the operator pressed and released volume up, volume down and power on the handset. [The physical result](photos/keys-15.png) shows the same six-event count as the simulated run.

## Side keys during iOS startup

The [loader](../loader/adt.c) enables both the touchscreen and the key poller after validating the physical wiring. The [Data stage](../user/volumes.c) checks all three boot arguments. The [button driver](../patches/0044-coral-physical-keys.patch) routes debounced state changes to the [consumer event service](../drivers/coral_touch_service.h). It polls every 16 ms. This leaves the standalone test's device queue independent of iOS.

The [key event](../drivers/coral_consumer.h) uses HID page 0x0C with usage 0x30 for side power, 0xE9 for volume up and 0xEA for volume down. Each reader has its own queue. A release goes to the reader that received the press. If a full queue blocks the release, the next poll retries it. A new reader never inherits a held key.

See the [live input row](touch.md#live-input-row) for the distinction between a usable physical switch, a connected reader and a completed event pair. A short press changing the visible interface is a separate check. The firmware long-press reset cannot establish that iOS received a side-button event.
