# What makes scrolling smooth, and what does not

The panel shows 90 pictures a second, so everything a frame needs has to be done in 11.1 ms: the app's own work on one
thread, the window server's drawing commands, and the GPU. This page lists what was changed on 2026-12-30, what it
brought, and which suspicions turned out wrong. Run numbers are starts of the phone. None of these runs was filmed.

## Where it stands

| Late frames in 1000 | Published on 2026-12-29 | A day later (runs 266 to 269) |
|---|---|---|
| Home pages | 20 | 14 |
| App Library | 429 | 170 |
| Settings, the main list | 124 | 62 |
| Settings > General | 47 | 32 |
| Settings > Apps | 65 | 63 |
| Opening and closing apps | 99 | 96 |

A late frame is one that comes after more than one refresh. The [gallery](gallery.md#a-day-of-making-it-smoother--runs-266-to-269)
has the long ones too. The same start measured twice differs by up to 10 %, and a phone that is 4 °C cooler does better
than any single change below.

- **Settings** is bound by the processor. Its main thread needs 6 to 9 ms a frame on average and 15 to 25 ms where rows
  are built.
- **Settings > Apps** had 32 to 51 late frames in 1000 in six passes (run 265). The first visit of all is much worse:
  iOS draws each app's icon and compiles GPU programs for it. It keeps the result, also over a restart.
- **The App Library** is bound by the GPU.
- **The keyboard** stops everything for 282 ms when it opens, 415 ms in the published version, and longer the first
  time. The program that shows it builds it on its main thread, in many small steps.

## What helped

| Change | Where | Effect |
|---|---|---|
| The GPU draws in tiles, in its own 1 MiB of memory | [`patches/metal/0009`](../patches/metal/0009-tile-memory-base.patch), `CORAL_TILES` | GPU time a frame: App Library 9.4 to 7.9 ms, Settings 6.6 to 4.8 ms, apps 6.1 to 5.2 ms (run 255) |
| The processors get their part of the 3 MiB cache before the RAM | [`coral_cache.h`](../drivers/coral_cache.h) | A line of 4 MiB takes 53 ns, not 125 (run 265). Settings gets 6 to 7 % more done in a second, in each of 14 turns with it on and off (run 264) |
| Threads have a home: what someone waits for on the four fast cores, background work on the small ones | [`patches/0090`](../patches/0090-homes-for-threads.patch) | Settings was on a small core in 35 % of its frames, not 45 % |
| The kernel's own threads wait for an interrupt, or rest while nothing happens, and stay on the small cores | [`patches/0087`](../patches/0087-wait-for-the-ring.patch), [`0091`](../patches/0091-the-gpu-rings.patch), [`0092`](../patches/0092-a-drawn-surface-rings.patch), [`coral_quiet.h`](../drivers/coral_quiet.h) | In late frames from 77 wakes per 11 ms (run 263) to 32 (run 264). Bluetooth's receiver alone had 47, with Bluetooth switched off too |
| The RAM is fast for programs that wait for it | [`coral_ram.h`](../drivers/coral_ram.h) | Google's table of processor speed and RAM speed |
| The largest core is used while it is worth it | [`coral_clock_control.h`](../drivers/coral_clock_control.h) | The [limits for the skin](cpu-thermal.md) hold only this core down, from 40 °C on. Below five sixths of the other fast cores' clock it is the last choice, above that the first |
| `frauddefensed` stays off | [`pixel_startup.py`](../tools/pixel_startup.py) | It kept one core busy for good, looking for Apple's signatures of fraudulent calls |

One fault is worth knowing: a request to the power sequencer could get lost, and the RAM then stayed at one speed until
the next start. `phone-usb status` shows `RAM E49` in that case. Since [`coral_power.h`](../drivers/coral_power.h) waits
for each request to begin it has not come back.

## What it was not

- **The shared cache's clock.** The bootloader leaves it at 1536 of 1613 MHz.
- **Interruptions.** Settings was pushed off its core less often in run 262, and was as slow as before.
- **Icons.** 2 % of what Settings does in late frames. The second pass over a list is as slow as the first.
- **The instructions for signed pointers**, which this processor lacks. Each is replaced by one ordinary instruction in
  the same place, with no way around.
- **`logd`.** iOS tidies its storage about 15 minutes after a start, and `logd` then fills a core for minutes. Tests
  should be over by then or start after it.

What remains is the amount of code. Settings waits for instructions more than half of the time: it misses the first
cache about 47 times in 1000 instructions, and nearly as often the second, which has 256 KiB on the three big cores and
512 KiB on the largest. At its full 2842 MHz the largest core gets 18 % more done with this code than the others.

## Before this phone is used for real

`coral_bypass.h` asks the firmware to let loads go ahead of older stores. That releases a guard against a speculation
leak (CVE-2018-3639), which matters where foreign code runs, as in Safari's web pages. It brought nothing that could be
measured, 137 ns in place of 144 (run 257). A build for daily use should leave the guard on, at least for WebKit's
processes.

## Measuring

With `CORAL_USB=1` the phone writes down why a frame was late. [All commands of the cable](hands.md).

```
phone-usb record 17      write down frames that take longer than 17 ms. Below 10: every frame. 0 stops
phone-usb frames         fetch it
phone-usb cache 0|1|2    the processors' part of the last cache off, on, or only measured (in the log)
```

- Only frames within 3 seconds of a touch count. The file has who ran and who waited, what the threads of the app and
  of the window server were doing, the clocks, and the processors' own counters for each thread.
- A thread's calls are read while its core is held still, for 120 µs at most. Before that, four of five came out cut
  off, and gave wrong suspects.
- **Compare inside one start**, by switching the thing on and off by turns. Two starts differ in heat, in what iOS does
  in the background and in what it has kept.
