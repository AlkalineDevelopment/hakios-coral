# Coral touch controller

Android's input stack identifies an `fts` device. The physical X axis runs from 0 to 1439 and the Y axis from 0 to 3039. Google's [Coral FTS module](https://android.googlesource.com/kernel/msm-modules/fts_touch/+/48d36bbf61fcdc6addb02df2f625554c66dbfa11/) selects the panel timings when available. The controller is an ST FTM5 on SPI. The smaller Pixel 4's [Flame touch port](https://github.com/NWylynko/ios-flame/blob/745c4341af86089efb0df851fa8a27fb8face624/xnu/patches/0085-flame-fts-touch.patch) and its [hardware gating correction](https://github.com/NWylynko/ios-flame/blob/745c4341af86089efb0df851fa8a27fb8face624/xnu/patches/0086-flame-cpufreq.patch) informed the register selection. The Mi 9 connects its ST controller over I²C.

## Passive survey

Start with the [Mac lab and Docker VM](direct.md), then build the survey and run it against a simulated board.

```sh
bash lab/linux.sh qemu
python3 tests/test_map.py -v
bash lab/arm64.sh touch
python3 tools/bootimg.py --kind touch
python3 tools/bootimg.py --kind touch --check
bash lab/board-vm.sh touch
```

The [survey](../loader/touch.c) contains no XNU and sends no commands to the controller. It reads GCC clocks, TLMM pin settings and RPMh metadata only after checking the matching live tree. The [database lookup](../drivers/coral_vrm.h) requires a bounded range inside the XBL/AOP reservation and distinct VRM records named ldoa14 and ldoa17. The probe writes its own RAM and the splash buffer, then requests a system reset after 30 seconds.

The screen uses hexadecimal. The clock vote masks the selected wrapper and SE4 bits. Branches are three bytes for master AHB, slave AHB and SE4. Bit 7 indicates a reported halt, bit 1 hardware clock gating, bit 0 enable. For SPI pins 51–54 and control pins 122/126/127/128 the bytes run left to right. Bits 0–3 are mux function, 4 input level, 5 output latch and 6 output enable. The control pins carry IRQ, AP/SLPI switch, reset and display rate respectively. The source word is DFS level zero when DFS is selected and the RCG configuration otherwise.

The [Linux GCC driver](https://github.com/torvalds/linux/blob/v6.12/drivers/clk/qcom/gcc-sm8150.c), [Pixel pin controller](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/pinctrl/qcom/pinctrl-sm8150.c) and [command database layout](https://github.com/torvalds/linux/blob/v6.12/drivers/soc/qcom/cmd-db.c) provide independent checks. QEMU uses [invented register values](../tests/touch.inc). Its model rejects unexpected reads, all writes and any access to SE4. A good result establishes a map and two supply addresses only. It says nothing about chip presence, power delivery or working touch.

### Physical readings · run 16

The [phone photo](photos/touch-map-16.png) shows these values, read once after ABL. The pin words are snapshots of the inherited configuration. No clock, regulator, GPIO or SE4 registers were written.

| Display | Hex | Interpretation |
| --- | --- | --- |
| CLOCK VOTE | 000003C0 | Wrapper branches requested, bit 14 for SE4 clear |
| BRANCHES | 00008280 | Slave AHB hardware gated, SE4 halted |
| DFS / SOURCE | 00000021 / 00000001 | DFS enabled, level zero selects the reference clock |
| SPI PINS | 00000010 | All four GPIOs in function zero |
| CONTROL | 10000000 | IRQ high, all four output drivers disabled |
| RSC ID / SLOTS | 00010700 / 800C8104 | v1 layout, DRV2 has eight slots with room for 16 commands each |
| IDLE | 00000001 | TCS0 idle at this sample. Enabling a supply still requires checking for existing users and requests. |
| DB BASE / BYTES | 85F20000 / 00001148 | Within XBL/AOP, much smaller than the simulated database region |
| L14 / L17 | 00042100 / 00041300 | Actual VRM addresses for digital and analog supplies, respectively |
| DB CHECK | 00000000 | Header and both lookups valid |

The addresses differ from the simulated ones. A later active probe must recheck both live resources and clock state before using them.

## XNU clock and firmware test

The [Coral driver](../drivers/coral_fts.c) is compiled as a separate XNU translation unit. The kernel build stages only the overlay source files and verifies them against the assembled tree. The unmodified upstream checkout remains separate. Rebuild the [RAM kernel, root, serial VM and local QEMU](direct.md) when switching revisions.

```sh
bash lab/arm64.sh se4
python3 tools/bootimg.py --kind se4
bash lab/verify.sh se4
for model in foreign mux halted wrong busy; do
  bash lab/phone-vm.sh se4 "$model" --quick || exit 1
done
bash lab/phone-vm.sh se4 se4
```

The `se4` profile opts in with `coral_fts=1`. It checks the map again, including the precise database size and addresses from run 16. It leaves the pins, supplies and clock source unchanged. The sole control is bit 14 of the clock vote at 0x0015200c. After bounded checks of the branches, firmware protocol, FIFO widths, depths and occupancy, it drops the vote it added. The number on screen is the vote sampled while active. PID 1 reads `kern.hakios.coral_fts` to render these fields. SPI protocol 1 with empty FIFOs is a necessary step toward communicating with the controller. This test sends no SPI command.

The QEMU test checks for the expected error on a different regulator address (4), existing pin mux (6), SE4 halt (26), different protocol (30) or busy serial engine (32). The first two must finish without a clock write. Every other case must request and release the clock while preserving unrelated vote bits. The VM captures the actual IOSurface, decodes its numbers and tests the reset path.

### Pixel readings · run 17

With the clock requested, the masked vote went from `0x03c0` to `0x43c0`. The three branch bytes were `00 82 00`. The hardware-controlled AHB branch retained its idle flag while SE4 became active. Clock source 1, firmware `0x100`, status 0, TX `0x20102964`, RX `0x20104900` and pin mask 0 all passed. The firmware word describes the serial engine. Establishing the ST chip's identity requires a separate transaction.

## Chip identity in XNU

Build the [direct kernel and root](direct.md), the reference `virt` image, and the test QEMU with the updated synthetic controller. The `ftm5` profile selects `coral_fts=2`. It requires both the live board wiring and the exact SE4 readings from run 17.

```sh
bash lab/linux.sh qemu
bash lab/arm64.sh ftm5
python3 tools/bootimg.py --kind ftm5
bash lab/verify.sh ftm5
for fixture in conflict stale slot1 fault other stall silent; do
  bash lab/phone-vm.sh ftm5 "$fixture" --quick || exit 1
done
bash lab/phone-vm.sh ftm5 ftm5
```

1. Hold the ST controller in reset. Select the application processor, configure GPIO 122 as input and leave the display rate line low.
2. Under the board RPMh mutex, inspect both ACTIVE slots in the APPS DRV2 bank for a conflicting command. Use only an idle, empty slot. Request 1800 mV on L14 and 2856 mV on L17, with at least 1 ms between requests. Each request sets voltage, PMIC5 LDO mode and enable in order. See [Google's power sequencing](https://android.googlesource.com/kernel/msm-modules/fts_touch/+/48d36bbf61fcdc6addb02df2f625554c66dbfa11/fts.c) and the [Linux RPMh mode table](https://github.com/torvalds/linux/blob/v6.12/drivers/regulator/qcom-rpmh-regulator.c).
3. Require fresh completion of all three commands per supply. Restore the command words and interrupt mask on success. An uncertain transaction ends the test. Never send an unsolicited request to turn a shared supply off. Acknowledgements count successful transactions, not independent voltage measurements.
4. Set GPIO 51–54 to function 1, 6 mA. Configure SPI mode 0, CS0, 8 bits, polled FIFOs at 4.8 MHz. Release reset. Read the event FIFO with `87`, watch for `03`, then read four bytes at `0x20000000` using `fb`. Require `36 39` in wire order. There is no scan command, flash operation or controller firmware download in this profile.
5. Return the GPIO configuration and SE4 vote to their previous state. The timed boot uses a system reset to reinitialize the board. It does not attempt to return an active display or a complete serial engine context to another running OS.

The emulator validates both slot choices, the voltage and command order, transfer bytes, clock lifetime, GPIO restoration and reported counters. It also injects a conflicting supply (41), stale completion (49), SPI timeout and abort (65), controller error (70), no ready event (71) and a foreign chip ID (73). A programmed response in the simulator only exercises this state machine.

### Pixel readings · run 18

The phone reported two successful regulator requests, controller-ready event `03`, and **`36 39 03 00`** in wire order over SPI. The four packet count includes three FIFO reads and one ID read. The final SE4 interrupt sample was `0x0c000081`. All setup and cleanup checks returned success. The VM deliberately returns a different tail, `12 34`, and delivers the ready event a read earlier.

## Finger tracking on the RAM root

`input` enables `coral_fts=3` and the physical key reader. After a successful chip check it sends the volatile active scan request `a0 00 ff`. The driver checks GPIO 122 every 8 ms, with a fallback read every eighth tick. It drains up to 32 events at a time. Reset or fault events stop the scan. A separate time bound keeps the thread from polling indefinitely.

[The decoder](../drivers/coral_contacts.h) follows the [Google ST event format](https://android.googlesource.com/kernel/msm-modules/fts_touch/+/48d36bbf61fcdc6addb02df2f625554c66dbfa11/fts_lib/ftsSoftware.h). It handles ten slots, checks both axes and accepts finger and glove contacts. The two major-axis bits in the first byte can vary. It remembers the last location for each release. XNU posts normalized coordinates to `/dev/hakios-touch`. PID 1 reads whole records without blocking, maps them back to native pixels and renders a 512-sample trail. The five-finger return shortcut stays disabled in this profile because there is no resident loader to resume.

On the **TOUCH** screen, tap and lift once, then drag at least 80 pixels and lift. The grid is a drawing guide. A long press with little movement counts as a tap. A drag counts when a move sample is at least 80 pixels from the start. The result requires both gestures, no invalid user-space records, a healthy driver and all fingers released. Input is in native display orientation regardless of the dock. The test allows 75 seconds on this screen, then requests a system restart.

Rebuild the kernel, RAM disk, reference VM and test QEMU as above. Run the following on the Mac.

```sh
bash lab/buttons.sh
bash lab/arm64.sh input
python3 tools/bootimg.py --kind input
bash lab/verify.sh input
for fixture in quiet tap lost other; do
  bash lab/phone-vm.sh input "$fixture" --quick || exit 1
done
bash lab/phone-vm.sh input swipe
```

The VM supplies ST wire bytes only. It checks the exact sequence of commands and the rendered counters and pixel positions. Quiet and tap-only cases must stay blue. The positive trace contains one tap, one drag, six moves and two releases. The error cases stop on a controller fault during scanning or a foreign ID before scanning. The host tests exercise all 65,536 header and tool combinations, the axis ranges, slot boundaries, overlapping strokes and ring wraparound.

## Touch during iOS startup

The [Mi 9 input notes](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/userland/userland/src/inject26.c#L249-L259) describe a wait for a digitizer when the event server has not opened it. Coral uses a built-in service and the physical contact decoder. It supplies no automatic gestures.

The hardware loader adds `coral_fts=4` on the supervised UFS and older timed startup paths after checking the physical CPU, timer, touchscreen wiring, buttons, sensor map and gauge. The Cortex-A76 handoff fixture lacks the required hardware identity. The driver checks the controller ID, supply map and SPI state as in the direct test. SE4 and SE7 use different pins. The drivers serialize changes to their shared clock vote register.

The [event builder](../drivers/coral_digitizer.h) emits one hand with one child per active finger, retaining the lifted finger for its release frame. It uses binary contact and the HID constructor's default finger dimensions. The change mask distinguishes motion and contact transitions. The original serialization test accepted a stale Touch bit on the final release. [The corrected check](#last-finger-release) asks the system decoder what the hand is doing.

The [queue client](../drivers/coral_touch_service.h) requires the same event-service entitlement as the temperature clients. It accepts one open reader. XNU's [IOSharedDataQueue](https://github.com/apple-oss-distributions/xnu/blob/main/iokit/Kernel/IOSharedDataQueue.cpp) carries the events. No user client method can submit a contact. The timed report collects flags only and saves no coordinates.

The report field `FT stage/error Hflags` uses the [FTS stage numbers](../drivers/coral_report.h). Stage 7 indicates active scanning. The decimal flags record events since boot. Add the values for all events seen.

| Value | Meaning |
| --- | --- |
| 1 | Digitizer published |
| 2 | An entitled client opened it |
| 4 | A client requested and received a queue memory descriptor |
| 8 | A client registered a notification port |
| 16 | The driver enqueued at least one physical contact frame |
| 32 | A queue write failed |
| 64 | A client closed the queue |
| 128 | The sensor thread stopped |

Even a successful queue write does not show whether an iOS view handled a gesture. That requires an actual change on screen.

[Run 82](hardware.md#2026-12-28--run-82--pixel-thermal-inputs-and-setup-preferences) reported `FT 7/0 H15` from a direct boot. The client opened the service, obtained the queue descriptor and registered notifications. These bits do not count touch events.

The original iOS 27.2.1 N104AP tree specifies a 32-bit `home-button-type` of 2 in `/buttons`. The [Mi 9 loader](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/arch/arm64/boot/src/run.c#L562-L571) records that missing this property led to an on-screen request for a Home button. The [Pixel UFS loader](../loader/adt.c) uses that gesture type. It omits the opposed-keys property because the Pixel's power and volume keys are on the same side. The [payload test](../tests/payload.c) walks the resulting tree. Neither the button description nor the [Setup option](dsu.md#applications-and-setup) creates a touch event.

### Queue record format

Runs 107 and 108 queued touches in the record format from before iOS 26. The reader took each frame, kept the hand and lost every finger, so no gesture could start. Button records did not change, which is why the side button worked.

Since iOS 26 the event service reader expects the 28-byte queue header in front of every record, and 160-byte digitizer records with coordinates as doubles. The OnePlus 7 Pro port [found the same failure](https://github.com/coreycusick/ios-guacamole/blob/59eafe8/NOTES.md) and reports working touch after changing both. The [Pixel encoder](../drivers/coral_digitizer.h) now writes that format.

On macOS 26.5.2 the [contact test](../tests/contacts.c) reads each frame with `IOHIDEventCreateWithBytesInternal`, the function used by the system's event service plug-in. It checks the number of fingers, their coordinates and touch state, then compares IOKit's own serialization byte for byte. The earlier test used the public `IOHIDEventCreateWithBytes`, which converts old records and so accepted the broken frames.

On the Pixel running 24B156, [run 109](gallery.md#interactive-home-screen--run-109) confirmed that a physical swipe opened the Home Screen and a second swipe changed pages.

### Last finger release

Run 107 cleared the individual finger but left the parent hand marked as touching. The old test expected the erroneous flag. On the Mac, decoding the old down, move and up sequence with `IOHIDEventCreateWithBytes` and reading the [hand Touch field](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/8205f6261fcad999bb2dd76b24e578662f9b92ca/userland/userland/src/inject.c#L1578-L1582) returned **1, 1, 1** for both a center and an edge contact. The [corrected encoder](../drivers/coral_digitizer.h) returned **1, 1, 0**. Releasing one of several fingers keeps Touch set until the final lift. The Mac [verification step](../lab/verify.sh) now uses the system decoder in addition to checking [raw fields](../tests/contacts.c).

The [Mi 9 implementation](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/8205f6261fcad999bb2dd76b24e578662f9b92ca/userland/userland/src/inject26.c#L346-L383) also preserves the edge where a contact began. The Pixel [decoder](../drivers/coral_contacts.h) uses the same normalized strips, 16/402 on each side, 16/874 at the top and 34/874 at the bottom. The edge bit stays on the finger through the lift and contributes to the hand's child mask. Moving from the center to the edge never changes an interior gesture into an edge gesture.

The hand and finger values matched the Mac HID constructors in 15,360 comparisons covering ten slots, down, move, lift and mixed edge origins. That comparison missed the [record format](#queue-record-format). It was a serialization check without dispatching events. Only physical interaction can establish the iOS result.

### Live input row

Once backboardd starts, the [UFS console](../drivers/coral_ufs_view.h) can show `T+0F K+0F U7 P0` in place of the app count. Warnings still take priority.

* `T` is the touchscreen and `K` the [physical buttons](buttons.md#side-keys-during-ios-startup). Each has a separate service, sender ID, lock and 32 KiB queue.
* `+` means the current reader opened that service, received a queue descriptor and registered a notification port. The following two hex digits are the cumulative flags in the table above. An open, subscribed reader with all three steps complete shows `0F`. The first successful enqueue adds `10` in hex.
* `U` identifies usable keys. `P` records keys with at least one press and paired release enqueued to the same reader. The mask is 1 for side power, 2 for volume up and 4 for volume down.

A connected reader can still ignore an event. Verify a swipe or button action against the visible iOS screen.

### Touch pins after the Linux relay

The direct test begins with the bootloader's pin state. The RAM startup path passes through Linux. In run 74, the Pixel reported `FT 2/6 H0`. At least one of the eight pins was in another function or configured as an output. The probe stopped before requesting the SPI clock, changing pins or registering the digitizer.

The `P` row records the same eight input bytes as the direct [pin survey](../loader/touch.c), in hexadecimal. The first word covers GPIO 51, 52, 53 and 54. The second covers GPIO 122, 126, 127 and 128. In each byte bits 0–3 describe the function, bit 4 the input, bit 5 the output latch and bit 6 output enable. The four digits after `C` show the wrapper and SE4 clock votes. The snapshot uses the inherited state only. The report never reads the registers during a panic.

### Touchscreen ownership during the relay

Run 75 measured function 1 on all four SPI pads after the Linux handoff. On this Pixel [the sleep pin group is the active one](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/google/sm8150-floral-qup.dtsi#21), which holds the pads in QUP4 mode even with no touchscreen driver. The [SPI controller driver](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/spi/spi-geni-qcom.c#1861) requests this sleep group during its probe.

The RAM relay needs USB and no touchscreen. Its [Coral panel initializer](../relay/panel.c) runs before [Linux populates platform devices](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/of/platform.c#502). A [bus check](../relay/touch_bus.h) requires the expected path, compatibility, register range, single active child and ST chip select. On a match it asks Linux to leave just that SPI controller unregistered for the lifetime of the temporary relay. Other controllers keep their original configuration. The flattened tree copied from `/sys/firmware/fdt` is unchanged, so the second stage still validates the original wiring.

`SE4 RESERVED` means the Linux node was marked unavailable before device creation. `SE4 UNCHANGED` means the check or update failed. XNU checks the actual inherited pin, clock, power and controller state in either case. A host test, [since removed](https://github.com/AlkalineDevelopment/hakios-coral/commit/70cbb7b), covered 16 combinations including other controllers, occupied buses, extra clients, malformed register properties and failed updates.
