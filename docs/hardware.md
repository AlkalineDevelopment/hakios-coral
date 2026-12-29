# Hardware record

## 2026-12-26 · Pixel 4 XL · display probe 01

**Passed on a handset.** A temporary boot showed the diagnostic. The phone restarted automatically and reached the stock Android welcome screen. The bootloader had been unlocked using Google's procedure, including a factory reset, before this test. No boot partition was flashed and the slot was unchanged. A [crop of the original photo](gallery.md) accompanies the [simulator reference](display.md). The measurements below are transcribed from the handset.

| Input | Value |
| --- | --- |
| Model and SoC | Pixel 4 XL MP, coral, SM8150 |
| Android at inventory | Android 13, TP1A.221005.002.B2, slot A |
| Bootloader | c2f2-0.5-8906123, fastboot, unlocked at test |
| Source | [4ad188e](https://github.com/AlkalineDevelopment/hakios-coral/tree/4ad188ed51f0498e1e91188ff4a52a7b2ba5f166) |
| Toolchain | Apple Silicon host, LLVM 23.1.8, AOSP mkbootimg v2, 4096-byte pages |
| Image | 86,016 bytes, SHA-256 `5b8a23acb01629f003aa2e1f92c0d710ccae9fd2c1419e9d317c436ef60ded1b` |
| Boot container | 67,108,864 bytes, SHA-256 `b8a4efce5025827a8d0688499d5981bd998146c231dfbbbb18fecb386204866a` |
| Boot arguments | Android header `console=null`, no kernel payload |
| Expected | Two color bars, two vertical rails, FDT results, reset requested after 45 seconds |

| Displayed field | Observed | Interpretation |
| --- | --- | --- |
| Stage | 01 FDT CHECKED | ABL entered our code and the live FDT passed inspection |
| Splash | 9C400000 + 36 MB | Reservation size 0x02400000 bytes |
| Viewport | 1440 × 3040, test pitch 5760 B | Aligned edges and text in the photo. No direct DPU pitch read |
| CPU EL / 16K field | 1 / 1 | EL1, CPU supports 16 KiB translation granules |
| kHz / 100 | 192 | 19.2 MHz counter |
| RAM banks | 2 | Count, no claim about the exact endpoints of both banks |
| Fixed / pools / memreserve | 26 / 8 / 0 | Includes the two known names for the same splash reservation |
| Final result | RAM MAP CLEAR | One bank covers [0x100000000, 0x140000000) and no checked reservation overlaps it |

The probe checked the proposed kernel window without reading or writing its contents. The map cannot exclude undocumented firmware ownership. Recheck every boot. The real panel retained scanout during this test. It still needs validation after XNU changes the memory and interrupt maps.

## 2026-12-26 · XNU test 02

**Kernel and child passed. Graphics and reset stalled.** Same phone, firmware and slot. Xcode 27.3 built XNU. LLVM 23.1.8 built the direct loader and the two Mach-O test programs. The v2 wrapper has the same Android arguments as probe 01. XNU received `-v debug=0x8 cpus=1 console_screen=1 rd=md0`.

| Artifact | SHA-256 |
| --- | --- |
| [Source c7a9470](https://github.com/AlkalineDevelopment/hakios-coral/tree/c7a94704ada10e68fae974f63bafe3a09383903d) | Git commit, see link |
| XNU development kernel | `af67d16d8d260ed514994a54e43daef3e649a8a3aea2b12536f8f97b32b0f0ce` |
| APFS root | `f2b76d93b7778e66486e50080d14c337a68b2ca9a63a150a37bec426a1cc0a5d` |
| ARM64 Image | `9a31acb5e5b52ef86c35d132d95d0cfb2a966b7ebc28cca26c9b4fdc63dc15df` |
| Android boot container | `0d6a5d7d330c3319038ce8da8643ccddccdf87454b0b76bd6c24653772c49312` |

The phone reported `BSD root: md0, major 1, minor 0`, APFS volume Root, the 1440 × 3040 framebuffer at 5760 bytes per row, and these final lines (transcribed from the display).

```text
CORAL PID 1
kern.osrelease=12377.121.6
hw.board.name=coral
hw.board.soc=sm8150
CORAL CPU=1 MiB=1023
CORAL ROOT apfs root_device major=1 minor=0
CORAL CHILD EXEC pid=2 parent=1
CORAL WAIT pid=2 exit=0
CORAL RAM TEST PASS
```

The log also warned about CPU topology and a missing swap file on the small RAM root. Neither prevented this test. The expected green IOSurface screen and 45-second reset never followed. The console remained there for over four minutes. A manual Power restart returned to Android, verified by ADB on slot A. No flash commands were sent.

### Regression reproduced

The original emulator agreed with the original kernel on virtual timer INTID 27. That gave a false positive. The Google timer's third interrupt specifier is `<1 3 0xf08>`. A private peripheral interrupt starts at 16, so CNTV is wired to 19. The loader checked this exact tuple but failed to pass the value to XNU. Moving the emulated timer to 19 reproduced the same last line with the unchanged test 02 Image. The next experiment changes the GIC driver and supplies `virtual-timer-intid` in the Apple device tree. The stock virtual machine retains 27.

The [Flame source](https://github.com/dimasmds/ios-flame/blob/b91463ab1ef083f81f6c3393593385aa996ceaf0/flame/mkadt.py) uses the same property. [Cepheus](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/devices/cepheus/board.dts) supplies it by boot argument. Here the value comes from the checked Coral configuration.

## 2026-12-26 · XNU tests 03–05

The same [timer-corrected image](https://github.com/AlkalineDevelopment/hakios-coral/tree/d5f8db508d7c919541392483037399290ba36818) reached the full-screen userspace marker on three consecutive temporary boots. Same hardware, Android build, v2 container type, XNU arguments, toolchain and RAM root as test 02. Only the GIC property and the kernel's handling of it changed in the boot path. Each new package gets fresh entropy.

| Artifact | SHA-256 |
| --- | --- |
| XNU development kernel | `7ceec53e29749f17fac9dc08c65c516f5e070be552c3c37014511d41b764fbda` |
| ARM64 Image | `f8777518afa42734e4503e5495c172d4fd4e7daec510c6f92f5a081c44c30e21` |
| Android boot container | `3b1f48b9dabb54ab0dd1bfc3587779181549cd31518046c530c53892cb5d34db` |

The expected result was a green screen from the test client and a return to stock Android without pressing Power. The live camera showed XNU OK, release 12377.121.6, APFS / MD0, one core, 1023 MiB, init PID 1, child PID 2, exit 0, IOSurface / BGRA, 1440 × 3040 and RESET AFTER 45 S. This screen is reachable only after the PID, sysctl, mount, spawn, wait and graphics checks. The 45 seconds start after the frame, well into the temporary boot.

| Run | Fastboot completed UTC | Android boot complete via ADB, UTC | Elapsed | Slot | Battery temperature on return |
| --- | --- | --- | --- | --- | --- |
| 03 | 19:53:55 | 19:55:51 | 116 s | A | 28.5 °C |
| 04 | 19:56:34 | 19:58:30 | 116 s | A | 28.9 °C |
| 05 | 19:58:55 | 20:00:51 | 116 s | A | 29.3 °C |

Times have two-second polling resolution. ADB checked the product, build, slot, device-tree selections, bootloader state and Android boot completion. Stock Android reported a watchdog boot reason after run 03. The observed restart timing matched the requested delay. There is no serial record of the final PSCI call on hardware. No host reboot request occurred after the temporary image started. The [QEMU run](direct.md) records the reset request via serial and exits on the reset.

No storage driver was enabled for these three boots. During run 04's bootloader preflight, the stock firmware returned sizes for all 15 partition names mapped to `sda` in Android. This is an independent reference for a future LUN 0 metadata check. It says nothing about DMA from this port.

## 2026-12-26 · Registers and camera verification

[Run 06](storage.md) checked the UFS controller registers in isolation. Runs 07 and 08 repeated the exact run 03 XNU container with the same expected result, firmware and arguments. Each reached XNU OK through the user process, the graphics result and the 45-second reset message. The phone returned to Android automatically. The [photo from run 08](gallery.md) has less glare.

| Run | Test | Fastboot completed UTC | Android complete UTC | Elapsed | Slot |
| --- | --- | --- | --- | --- | --- |
| 06 | Registers | 20:06:11 | 20:07:36 | 85 s | A |
| 07 | XNU | 20:10:35 | 20:12:31 | 116 s | A |
| 08 | XNU | 20:16:04 | 20:18:02 | 118 s | A |

[Run 09 and run 10](storage.md) checked the controller again, then verified the primary GPT on LUN 0. All 15 entries matched. The phone returned to stock Android after both temporary boots.

## 2026-12-26 · Memory expansion

[Board runs 11–12](platform.md) found a 4096 MiB contiguous span. Indexing the tree reduced check time from 20,646 to 3,452 ms, with identical results. Android recovered after both tests.

[Run 13](https://github.com/AlkalineDevelopment/hakios-coral/tree/28d6eda8f8ec2e11ccc0fae75cbda14531a440d4) used the same XNU binary, flags and physical setup as runs 03–05. The loader and user process now require a larger memory window. The expected result appeared on the [camera](gallery.md) with MEMORY MIB 2815, APFS / MD0, PID 1, child PID 2, exit 0 and RESET AFTER 45 S. This verifies what XNU reported and a successful single-core run. It does not stress every page.

| Artifact | SHA-256 |
| --- | --- |
| XNU | `7ceec53e29749f17fac9dc08c65c516f5e070be552c3c37014511d41b764fbda` |
| RAM root | `a9cade80c8a560563841057725ea961e5cce14c903ea1608c5d9020c43e08e5c` |
| Image | `c6e91abbf40b91376d2734689c1ed4436e72ce33fbcf7a70a7f54ec10b6f4065` |
| Android v2 container | `7d152c02d86c72b8718fbbb38e180c6fe9ec07f98d6d9509f75713a414a432a6` |
| Raw frame on both emulators | `a3f7f17339c3dff597bb5d3ca784592776b2b06f9e3d4d3dbca9b8a6e5ad9ba9` |

The serial VM reported 174,499 free pages at VM bootstrap. Both VMs confirmed reset. Giving the phone Image a synthetic reservation in the last page of the proposed window prevented XNU entry without changing the panel or the RAM guards.

Fastboot completed at 20:36:48 UTC, Android on slot A at 20:38:30 UTC (102 seconds, 28.7 °C). No host intervention. The next test targets the keys on the PM8150.

## 2026-12-26 · Run 14 · PM8150 keys

[Source 76fe361](https://github.com/AlkalineDevelopment/hakios-coral/commit/76fe361b865e16301687bbdd9919b141e8a3e2de) added a [read-only key profile](buttons.md) to the run 13 platform. Same Pixel, MP overlay 10, TP1A.221005.002.B2, slot A, bootloader c2f2-0.5-8906123, Xcode 27.3 and LLVM 23. XNU boot arguments were `-v debug=0x8 cpus=1 console_screen=1 rd=md0 buttons=1 buttons_steps=5`. The profile has no UFS driver.

| Artifact | SHA-256 |
| --- | --- |
| XNU | `148ae53b3485c16664804ee3111f8bfa0c57b958bcdb8fd6b91d6a879ff4e671` |
| RAM root | `713ad038b189c99734fe2a0c9688cc51a723d77ea3a6bdbfdd24e938c2a7b416` |
| Image | `a9ed69c26098350edde95d1d8eb9accd215b5c0317fba7477c267c022c8f945d` |
| Android v2 container | `0dc58ffd8fd424bc3763af3ebd31d15f0fe7527a21d5d1b1ec979fd990af59fa` |

Before USB, 67 upstream scenarios and the new generation-2 and nonblocking queue tests passed under ASan and UBSan. Both local VMs produced the run 13 graphics result. With this exact Image, the Pixel VM showed stage 4 and zero reads when the observer denied transfers, stage 5 and no events when idle, and six events including all three releases when stimulated. It reset after 47.6 host seconds in the last case.

The camera showed XNU OK, then all three inputs ready, released and polling. [With 36 seconds left](photos/keys-14.png) there were 1,250 successful transfers. [With one second left](photos/keys-14-late.png) there were 5,348, no bus error and zero input events. This confirms live sampling on the handset. Run 15 below tests presses and releases. Fastboot completed at 20:51:00 UTC. ADB confirmed Android ready on the same build and slot at 20:52:42 UTC (102 seconds, 27.2 °C). Next, check the touchscreen supplies, pin mux and clocks.

## 2026-12-26 · Run 15 · Three physical buttons

**Passed on hardware.** A second temporary boot reused run 14's exact image, source, hashes, arguments, setup and tools. The only change was a person pressing and releasing each key, one at a time, with the phone still in its dock.

The camera showed volume up held, then both volume keys seen with four events. Power completed the set. [The saved photo](photos/keys-15.png) shows `3 KEYS TESTED`, all three seen, six queue events and 5,000 successful reads with four seconds remaining. This demonstrates handoff from PM8150 through the kernel's debouncer and devfs into PID 1, which refreshed the IOSurface. No key was stuck down. This run did not test the touchscreen or iOS applications.

Fastboot completed at 20:58:07 UTC and ADB confirmed the same Android build, slot A and boot-completed flag at 20:59:48 UTC (101 seconds, 27.5 °C).

## 2026-12-26 · Run 16 · FTM5 platform survey

[Source c117be6](https://github.com/AlkalineDevelopment/hakios-coral/commit/c117be6b87bf8ae1f51efcb34f0fa8b295301aa3), LLVM 23, same handset, ABL, OS, slot and DTBO as run 14. A freestanding ARM64 test without XNU or kernel arguments. The local VM rejected Flame, invalid wiring, a shifted database extending outside the reservation and duplicate regulator names. With the positive fixture the timer reset it after 30.0 seconds.

* Image SHA-256 `25cda7c64147759c6753278d87e132b68b83b9d4f560c58b13ec3e0bc59b333d`
* Android v2 container SHA-256 `f905bf4382760c5cfb083a90f2957305ec3a509ca5809e281693decdc866b99d`

[The hardware readings](touch.md) show an idle RPMh TCS, both VRM addresses, the SE4 clock off and the four SPI pins in GPIO mode. The last field, DB CHECK, was zero. Fastboot completed at 21:01:26 UTC, Android was fully booted at 21:02:37 UTC (71 seconds, 28.1 °C) on the same build and slot. Next step is a bounded SE4 clock and firmware check.

## 2026-12-26 · Run 17 · GENI SPI

[Source 20ed15f](https://github.com/AlkalineDevelopment/hakios-coral/commit/20ed15f9e7fad50ad8324b2f50e495ee4063168b), XNU with `coral_fts=1`, same Pixel and Android build as run 16.

* XNU SHA-256 `9f6abaf34ba0829fcb67556375cffeb1466e20fe04c0baa26134ccd3dc14b11b`
* APFS SHA-256 `c84abe73f6bf1ffe03eba5dd9efe07a40e91f101f130c79584af58f400d79092`
* Image SHA-256 `bef17e914efb98820772167f1787e87746d3e6bffba8aa73b484dce7465c863b`
* Android v2 container SHA-256 `926da318fe4763eccb6c03ca2dfb24fac03da4727790df89fe39c4fc4b1ee482`

[The photo](gallery.md#spi-controller--run-17) shows SE4 READY, stage 4, error 0. XNU requested and released its clock bit. No regulator, pin or SPI command was issued. Fastboot completed at 21:07:52 UTC. ADB confirmed Android boot-completed on slot A at 21:09:34 UTC (102 seconds, 27.9 °C).

## 2026-12-26 · Run 18 · ST FTM5 identity

[Source 81370d9](https://github.com/AlkalineDevelopment/hakios-coral/commit/81370d97ffe1093ccfd95d10148298650747b09a), XNU with `coral_fts=2`. The reference VM and both positive plus six negative Pixel VM cases passed.

* XNU SHA-256 `cfd9c7cc05b4a195217db6aaf7af215b21d2823580c8712d07b4c23673df63e6`
* APFS SHA-256 `8e4c60845984261aadca6577dc1995c87e70b6aadedf868ff87f5666e20730f4`
* Image SHA-256 `437ed8c8591508e03d1dffacefc0dd9700798523337ba98bc1a5a92ac6c638ec`
* Android v2 container SHA-256 `67dc1f0ca1fc5c4210fe5760c07d2591c76b9d3f04ca756af2be182ca2523017`

[The photograph](photos/ftm5-18.png) shows stage 5, error 0, both requests acknowledged and the chip ID `3639`. This verifies the SPI link up to a physical ID read. The program left finger scanning disabled.

Fastboot completed at 21:18:20 UTC. Android returned at 21:20:02 UTC (102 seconds, slot A, 27.6 °C). The stock `fts` input device again reported 0–1439 and 0–3039 as its coordinate ranges.

## 2026-12-26 · Run 19 · Live contact tracking

[Source 4b511c9](https://github.com/AlkalineDevelopment/hakios-coral/commit/4b511c9d4a5a52dfa0afb2414d6d3b8aba972e65), `input` profile. The reference VM passed its APFS and graphics tests. The same ARM64 Image in the Pixel VM decoded the ten-record synthetic gesture and restarted after 82.6 seconds. The quiet, tap-only, controller fault and unrelated ID tests passed.

* XNU SHA-256 `e22894e00ab13f6d843a90d37e56e862da4568f3e149a7b2d248fad3afdd2a09`
* APFS SHA-256 `4cfcdd77d30117851f8f78e042c7811e9c8183531b92b8283f8cf138af1f3871`
* Image SHA-256 `a5d55e022aee6d22e1e7bd2e3d0b276124a882666b53ce244d23ce0e6dab3d3e`
* Android v2 container SHA-256 `ad677c72a0f68a64519d8ecee30a32f077cf4a26f61e76fc2b279050eba2dcf9`

The Pixel ran with `coral_fts=3 buttons=1 buttons_steps=5` on the same handset and firmware as run 18. XNU and APFS passed first. The tabulation below distinguishes camera evidence from a live reading.

| Reading | Taps | Drags | Moves | Releases | Events | Remaining |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [Photo Booth still](photos/drawing-19.png) · TAP ONCE | 0 | 12 | 1039 | 12 | 1063 | 49 s |
| Live preview · TOUCH PASS | 1 | 12 | 1039 | 13 | 1065 | 3 s |

The operator drew a smiley, then tapped. The final live total agrees with 13 press events, 1,039 moves and 13 releases. The still taken after the last tap caught a dark display at restart. This verifies physical contact reporting and software-rendered feedback through our client. Apple applications, multi-finger input on hardware and touch latency remain unverified.

Fastboot completed at 21:25:24 UTC. ADB confirmed Android boot-completed on slot A at 21:27:40 UTC (136 seconds, 28.0 °C). Android reported the original X and Y ranges. The next interaction test should exercise navigation and simultaneous input.

## 2026-12-26 · Run 20 · CPU availability and copy benchmark

[Source 7e749ca](https://github.com/AlkalineDevelopment/hakios-coral/commit/7e749cac2c0b49308b22d0ea8990a1864738d884), freestanding `soc` test on the same phone, bootloader, Android slot and firmware as run 19. No XNU arguments. LLVM 23. The six VM cases and 33,282 host copy and fill cases passed.

* Image SHA-256 `1639a7d45eb31c0633605994f1326366cc2410084699634c1164aa289ba956f8`
* Android v2 container SHA-256 `7fa09cfd6bc4c6142b1efa224378790a5fd7445ce452703708ba457385d8f2ba`

The camera showed PSCI 1.1 and 7 CORES OFF. The boot CPU alone was on. No pending or unknown state, no memory comparison error. [Detailed timings](platform.md#pixel-timings--run-20) below the CPU report. Fastboot completed at 21:32:23 UTC and Android boot-completed on slot A at 21:33:36 UTC (73 seconds, 28.0 °C). The next experiment is to describe two CPUs to XNU and verify the second processor joins the scheduler.

## 2026-12-26 · Run 21 · 2 cores active in XNU

[Source fa14698](https://github.com/AlkalineDevelopment/hakios-coral/commit/fa14698549c06eae7e49e9b9e57aa4bd6ceba49f), `smp2` profile. Same Pixel, slot, firmware and toolchain as run 20. Requested `-v debug=0x8 cpus=2 console_screen=1 rd=md0`. Expected 2 active CPUs and a join mask of 3. The camera captured **SCHEDULER OK**, 2 CPUs, 2 active, mask 3, 2,815 MiB, child PID 2 and exit 0. The last line read `RESET AFTER 45 S`. ADB verified the original stock build on slot A 89 seconds after fastboot finished. No intervention or partition writes by the test. Next, request four CPUs with the same kernel and root.

* XNU SHA-256 `60d9452436cc06d4fb76ed487b4fb77a9954a53b81a475d2ca3fb11d73832be8`
* APFS SHA-256 `543eb649798ed7c85f17e9bce1d2dcedcb3a7044207f05ab857bc77c1a58aa17`
* Image SHA-256 `8cad12c2734f4c621e67d8420ebd30bb31cc6f956375b49c35b050600c5e7885`
* Android v2 container SHA-256 `909fb33fb7572c7cd12f8b0e7f1fe171d3631790be4c97749530a7d82bf2410a`

## 2026-12-26 · Run 22 · 4 cores active in XNU

[Source fa14698](https://github.com/AlkalineDevelopment/hakios-coral/commit/fa14698549c06eae7e49e9b9e57aa4bd6ceba49f), `smp4` profile. Same Pixel, slot, firmware and toolchain as run 20. Requested `-v debug=0x8 cpus=4 console_screen=1 rd=md0`. Expected 4 active CPUs and a join mask of 15. The camera captured **SCHEDULER OK**, 4 CPUs, 4 active, mask 15, 2,815 MiB, child PID 2 and exit 0. The last line read `RESET AFTER 45 S`. ADB verified the original stock build on slot A 89 seconds after fastboot finished. No intervention or partition writes by the test. Next, request all eight CPUs.

* XNU SHA-256 `60d9452436cc06d4fb76ed487b4fb77a9954a53b81a475d2ca3fb11d73832be8`
* APFS SHA-256 `543eb649798ed7c85f17e9bce1d2dcedcb3a7044207f05ab857bc77c1a58aa17`
* Image SHA-256 `480dde476b0ec8233278b4ba78fe21f6a16442d39ae97d4f29eb6b0704571208`
* Android v2 container SHA-256 `f915178ae881b73d0f9c91449592d1d899c2ed1108c940470e7db2a7763dda79`

## 2026-12-26 · Run 23 · 8 cores active in XNU

[Source fa14698](https://github.com/AlkalineDevelopment/hakios-coral/commit/fa14698549c06eae7e49e9b9e57aa4bd6ceba49f), `smp8` profile. Same Pixel, slot, firmware and toolchain as run 20. Requested `-v debug=0x8 cpus=8 console_screen=1 rd=md0`. Expected 8 active CPUs and a join mask of 255. The camera captured **SCHEDULER OK**, 8 CPUs, 8 active, mask 255, 2,815 MiB, child PID 2 and exit 0. The last line read `RESET AFTER 45 S`. ADB verified the original stock build on slot A 90 seconds after fastboot finished. No intervention or partition writes by the test. Next, keep all eight CPUs and increase the memory handed to XNU.

* XNU SHA-256 `60d9452436cc06d4fb76ed487b4fb77a9954a53b81a475d2ca3fb11d73832be8`
* APFS SHA-256 `543eb649798ed7c85f17e9bce1d2dcedcb3a7044207f05ab857bc77c1a58aa17`
* Image SHA-256 `84ec3a7dfcfb0807b58bbbdf8b61d67d860051e8be5ec0ca2703a04c962be6a0`
* Android v2 container SHA-256 `dc288fc06939b68ae55c7dfb17c76f581c6dc7bf2d832801523d5eaffcd5b7ce`

## 2026-12-26 · Run 24 · The upper four GiB

[Source cba7fe2](https://github.com/AlkalineDevelopment/hakios-coral/commit/cba7fe2a1c960085bfe8888ae761b0723cfe7513), `smp8` profile. Same hardware and toolchain as run 23, `-v debug=0x8 cpus=8 console_screen=1 rd=md0`. Increased only the RAM profile and the test's expected memory count. The [camera image](photos/upper-24.png) showed the expected 4,095 MiB, eight active CPUs, mask 255, child 2, exit zero and **SCHEDULER OK**. The last line was `RESET AFTER 45 S`. ADB verified stock Android on slot A 87 seconds after fastboot finished. Both QEMU paths produced the same viewport. The next step is to inspect the lower bank and dynamic DMA requests without accessing the proposed regions.

* XNU SHA-256 `60d9452436cc06d4fb76ed487b4fb77a9954a53b81a475d2ca3fb11d73832be8`
* APFS SHA-256 `0a45f73a6cfaae74a7b2d42baef004b8ce88dfb71382510d21f1043d59954f19`
* Image SHA-256 `ec2360e036ff9682e0909a86daa34ccc665b2470331520ee9a82ebf17b5e505b`
* Android v2 container SHA-256 `a37aa3d373f8302d9bf34dccef39aea949c0348cbcb448f8cc65de7767a80b21`

## 2026-12-26 · Run 25 · Two banks and eight dynamic allocations

[Source b0f20d9](https://github.com/AlkalineDevelopment/hakios-coral/commit/b0f20d98150c0f862d7b42b7939a21bc03838c16), `banks` profile. Same phone, firmware, slot and LLVM 23.1.8. Standalone Android v2 image with `console=null`. Expected a 972 MiB lower bank, 52 MiB gap and 5,120 MiB upper bank. The [observed display](photos/banks-25.png) showed **BANKS CLEAR**, low 972, high base 3072, high 5120, sum 6092, 26 fixed ranges, eight requests totaling 228 MiB, mask 255, clear 1 and map ready 1. Last line `RESET AFTER 30 S`. Android returned automatically on slot A in 71 seconds. The test inspected only metadata for the proposed regions. Next, move the XNU base down to `0xc0000000` under the same checks.

* Image SHA-256 `3c7cce74ff7fc693203d049ab5c8b2155afd6fea77b8a8fe54284df33746ddd9`
* Android v2 container SHA-256 `44dc8f27551962551053619bc70a9624d9859dba58d653dd62db39fadfc06f53`

## 2026-12-26 · Run 26 · XNU in the 5 GiB upper bank

[Source 3b2b782](https://github.com/AlkalineDevelopment/hakios-coral/commit/3b2b782f0406e222b3b26a03b28d7d8389707a86), `smp8` profile. Same firmware, build tools and hardware. Boot arguments `-v debug=0x8 cpus=8 console_screen=1 rd=md0`. Expected 5,119 MiB and a join mask of 255 after moving XNU to the verified 5 GiB bank. [The phone](photos/five-26.png) showed eight active CPUs, mask 255, 5,119 MiB, APFS, child 2 exit zero, **SCHEDULER OK** and `RESET AFTER 45 S`. ADB confirmed stock Android on the original slot 90 seconds after fastboot finished. The next tests measure the inherited panel signal and exercise memory with a workload.

* XNU SHA-256 `60d9452436cc06d4fb76ed487b4fb77a9954a53b81a475d2ca3fb11d73832be8`
* APFS SHA-256 `f083de8d3edf33be75386c63ccdb5560bf9fa6b34be29220091d0849e6762be0`
* Image SHA-256 `5e5a9df05be5d0e9e39d7736e5f4731260f9b14d11a3e0992b59028837e63621`
* Android v2 container SHA-256 `27d34bd6d09030493e5ff5455463fa6c7b7dda85f3758a9303a0343e62470c3e`

## 2026-12-26 · Run 27 · Inherited panel cadence

[Source 44996ed](https://github.com/AlkalineDevelopment/hakios-coral/commit/44996ed84582b9bbce561bea128b4896c2daa830), `panel` profile. Same Pixel, build, slot and toolchain. Standalone Android v2 image with `console=null`. Expected a 60 or 90 Hz pulse train if the bootloader left the primary TE input active. The [camera](photos/te-27.png) recorded two DSC modes, GPIO 8 mux 1, output disabled, 49 rising edges, 16,686 µs median, 16,684 µs minimum, 16,689 µs maximum, all 48 periods in band and **60 HZ SIGNAL**. Last line `RESET AFTER 30 S`. The stock build returned on slot A after 72 seconds. There was no panel programming. A later 90 Hz test must measure the changed cadence separately.

* Image SHA-256 `32e96210ffa4a2ffb7c6fd74144c5063c5597efd3f1015627fade7ab3268f1f6`
* Android v2 container SHA-256 `f13e0104493a451ba90306ac6d7434a11ffa3a9233cbf7c68ab68b35490178d4`

## 2026-12-26 · Run 28 · Eight-worker load with weighted migration

[Source 1137f94](https://github.com/AlkalineDevelopment/hakios-coral/commit/1137f94d6a6555e8c408e08f8c758d69e34ecfd0), `smp8` profile. Same handset, toolchain and firmware. Boot arguments `-v debug=0x8 cpus=8 console_screen=1 rd=md0 coral_spill=1`. Expected the [worker mask](smp.md#worker-dispatch) to cover all CPUs. The [photograph](photos/load-28.png) shows eight workers, CPU mask 255, 131,072 pages, zero bad pages, error 0, eight active CPUs, join mask 255, 5,119 MiB and **LOAD PASS**. Last line `RESET AFTER 45 S`. Android returned on slot A after 91 seconds without intervention. Next, compare a performance-first boot with the default scheduler.

* XNU SHA-256 `6442f423eaa7898db923690175b308d6398d5679dcc051a7ffd2f6a969b865ca`
* APFS SHA-256 `465c5848345323b1d0001e7e2ec2e92dbe44584947ea4e9e378bf879905f90a5`
* Image SHA-256 `d5c144ca5df23d2b5a87f340f3104d625d42d1844ffbef807aac35f847829893`
* Android v2 container SHA-256 `87e47006253ab87ad464cbdc727763f3ba5628986f108e7b1156b04285bf72c7`

## 2026-12-26 · Run 29 · Performance-first XNU boot

[Source 9b6f0b6](https://github.com/AlkalineDevelopment/hakios-coral/commit/9b6f0b6f059e05fbd39a089032b0df77f85adb79), `prime` profile. Same firmware, toolchain and physical handset. Used `-v debug=0x8 cpus=8 console_screen=1 rd=md0 coral_first=7` without the weighted migration option. Expected physical core 7 to enter XNU, the original core to return to the scheduler and the 2 GiB workload to pass. The [camera](photos/prime-29.png) captured **BOOT CORE 7**, eight active cores, both masks 255, all 131,072 pages checked, zero bad pages, no error, 5,119 MiB and **LOAD PASS**. The last line was `RESET AFTER 45 S`. ADB verified the same Android build on slot A after 89 seconds. Use this CPU order for subsequent system tests. Performance comparisons remain open.

* XNU SHA-256 `1e8de58a2b3b579987b21a8f9cc9775a141748416ce8e0b0c51fa6d032c8b06f`
* APFS SHA-256 `82b1a288d89e6687bc9438846cbdb5ee6a5e48013240f5d1fdcc729ab1a04a50`
* Image SHA-256 `7bfe6fe55252e11dfe55a58cfb5909b0dbb10d63e6b2a94f2744708bc2d6c7c0`
* Android v2 container SHA-256 `ca0514a3a7b444356dce55e026342c466d9790dbabdacc722504c6254ddbb021`

## 2026-12-26 · Run 30 · iOS 27.2 system volume reads

[Source 8c54659](https://github.com/AlkalineDevelopment/hakios-coral/commit/8c546596a0c41017f274bb5981f31cb6ccd3f5bb), `system` profile. The 46,922,152-byte Image ran from RAM. [Photo and reference](gallery.md#ios-272-volume-reads--run-30). The open first process switched to the stock System root and mounted both Cryptexes read-only. All 15 file sizes and CRC32 values matched the Mac. ISAR1 sampled mask 255, both pointer authentication masks zero. The first process executed no Apple programs. Fastboot finished at 22:58:48 UTC and Android boot completed at 23:00:18 on the same build and slot A. Both local simulations reset, their full frame digests matched and the real phone needed no intervention.

* XNU SHA-256 `6c1daa960cede09b1af357a184f22b594eff4576a0eacfce396dec5ba219ada4`
* APFS SHA-256 `cb62d520c806ca29177e2b667773fcf4c7e920f890a60d16f4c2dbb96de4d39e`
* Image SHA-256 `92598c316711e6e934a6d875a2cb6381f9e0ad4935ae07ab359c70f0c92aef25`
* Android v2 container SHA-256 `5f7373850a629670b054235de80b7e33c761fbf6e17904828d52096a1034bb14`

## 2026-12-26 · Run 31 · iOS 27.2.1 system volume reads

[Source 8c54659](https://github.com/AlkalineDevelopment/hakios-coral/commit/8c546596a0c41017f274bb5981f31cb6ccd3f5bb), `system` profile. The 46,954,920-byte Image ran from RAM with build 24B156. [The phone and QEMU](gallery.md#ios-2721-volume-reads--run-31) showed three read-only mounts, 15 matching files and zero errors. XNU started on core 7. The sampled CPU mask was 255 and both ISAR1 pointer authentication masks were zero. The open first process read the files without executing Apple programs. Both emulators produced the same frame and reset. Fastboot finished at 23:05:54 UTC. ADB confirmed stock Android on the same build and slot A at 23:07:24 UTC, 90 seconds later.

* XNU SHA-256 `6c1daa960cede09b1af357a184f22b594eff4576a0eacfce396dec5ba219ada4`
* APFS SHA-256 `794734c98e5d291faae2d50f5d3e29046e3be74b5185559cc8af3ce65a78d650`
* Image SHA-256 `618cf2a18b298393a71e5cfaa1df4725ccaf3ee24845c1832dede2e09d086dd9`
* Android v2 container SHA-256 `c9fc83545054d20171864e511e8ed23651009bb4acc30bf7a2d8b7a91386544d`

## 2026-12-27 · Run 32 · Kernel profile check, 25-second display

[Source 024b367](https://github.com/AlkalineDevelopment/hakios-coral/commit/024b367b271076bda1df2423393d13977db5081c), `system` profile. Temporary RAM boot with iOS 27.2.1 build 24B156. In both [simulations](userspace.md#checking-the-boot-profile) the kernel reported mask 63 and the file test matched 15 of 15. Fastboot completed at 01:37:07 UTC. ADB confirmed Android on the original build and slot A at 01:38:17. The host measured 70.34 seconds to recovery and estimated 55.55 seconds to Android kernel startup. The phone screen was unobserved.

* XNU SHA-256 `e00002f1af4d89e0d6da932708428b06db5bf3e14ee38fd8b064e8708afc3373`
* APFS SHA-256 `31780e80c073793e9e5a5ca6e8510f0268488997d8452648969e0dffddc1fd5d`
* Image SHA-256 `456c08044a8ee845f0eb36d2a61c3e3dbcc946652bc2d3c6175e605c19feac76`
* Android v2 container SHA-256 `53fd3622eaf6beb8f3c22b61164a365fb2042b2d389e38956678312efb8d23a9`

## 2026-12-27 · Run 33 · Kernel profile check, 45-second display

[Source 024b367](https://github.com/AlkalineDevelopment/hakios-coral/commit/024b367b271076bda1df2423393d13977db5081c), `system` profile. Temporary RAM boot with iOS 27.2.1 build 24B156. The kernel, source, release, board and file inventory were the same as run 32. Only the success delay was changed deliberately. The loader generates a new seed on each build. Both local simulations reported mask 63, matched 15 files and reset. Fastboot completed at 01:40:02 UTC. ADB confirmed Android on the same build and slot A at 01:41:33. Recovery took 90.80 seconds and the Android kernel start estimate was 75.46 seconds. There was no camera observation.

* XNU SHA-256 `e00002f1af4d89e0d6da932708428b06db5bf3e14ee38fd8b064e8708afc3373`
* APFS SHA-256 `bfa70c6471a0354fdf7ad76a4a72b0f8935c5242b57462177c19ea7ad94686a3`
* Image SHA-256 `c41dee8602974d0a49d97d7b0fba15ab3230c4b4170cc1b76528c8b27584bf13`
* Android v2 container SHA-256 `60d95640a4e72225e41d6480b6fec52b641ade04bb431793fcfd96278c3881c9`

### USB timing evidence

| Run | Success hold | Error hold | Fastboot to estimated Android kernel start | Fastboot to verified Android |
| --- | ---: | ---: | ---: | ---: |
| 32 | 25 s | 6 s | 55.55 s | 70.34 s |
| 33 | 45 s | 6 s | 75.46 s | 90.80 s |
| Change | 20 s | 0 s | 19.91 s | 20.46 s |

After fastboot acknowledged the RAM boot, the Mac recorded its monotonic clock. On recovery it checked the same handset, Android build, slot A and completed startup. For each of five ADB reads it subtracted Android uptime from elapsed host time at the midpoint of the read. The table uses the median. Reading spread was at most 0.01 s within each run. That spread describes sampling consistency, not clock accuracy.

The 19.91 s shift closely follows the switch in success delay. The missing-block test in QEMU took the six-second error path. Android reported `watchdog` after run 33, as it had after the photographed run 31. The reset reason alone cannot distinguish success from a fault. Both runs provide **indirect** evidence of the expected path. The host had no XNU serial log or photo from either physical run. Neither test started iOS services on the phone.

## 2026-12-27 · Run 34 · Visual check of the kernel profile

Rebooted the **unchanged run 33 image** from RAM. The checksums for the kernel, APFS, Image, unpacked Image and Android container matched the archived files before boot. The Android container SHA-256 was `60d95640a4e72225e41d6480b6fec52b641ade04bb431793fcfd96278c3881c9`. The source and settings remain those of run 33. The stock recovery archive also matched its Google checksum.

[The phone display](gallery.md#kernel-profile-on-hardware--run-34) reported 27.2.1 / 24B156, kernel mask 63, three read-only volumes, 15 matches out of 15, stage 7, error 0, boot core 7, CPU mask 255 and zero for both pointer authentication masks. This is direct visual evidence for this run. The first process performed file checks only.

Fastboot acknowledged the temporary boot at 02:45:52.898 UTC. Android completed startup at 02:47:22.527 UTC, after 89.63 s. The estimated Android kernel start was 75.72 s after fastboot. ADB verified the same device, stock build and slot A.

## 2026-12-27 · Run 35 · Updated RAM boot profile

[Source 4b556b9](https://github.com/AlkalineDevelopment/hakios-coral/commit/4b556b9), iOS 27.2.1 build 24B156. The independent payload test checked the updated kernel command line. Both emulators drew the same frame and reset. The [phone photo](gallery.md#updated-ram-boot-profile--run-35) shows three read-only volumes, 15 of 15 file checks, kernel mask 63, CPU mask 255, boot core 7 and zero errors. No Apple programs ran.

Fastboot acknowledged the RAM boot at 03:26:03.138 UTC. ADB confirmed the same Pixel on Android TP1A.221005.002.B2, slot A, at 03:27:31.911 UTC, 88.77 seconds later. The recovery archive matched the published checksum. No partition was flashed.

* ARM64 Image SHA-256 `5852c0e7700357520b0720654480a74c03c73cf2b8efcda05cbddd7c7846d7c9`
* Android container SHA-256 `84eca52408dc82dbf62c7efdab7ca45dfa12bfffb00b490dcb0fe85f925f3661`

## 2026-12-27 · Run 36 · Apple vm_stat on the Pixel

The first Apple executable observed on this handset was `/usr/bin/vm_stat` from iOS 27.2.1, build 24B156. The Mac checked its signature and arm64e architecture. The open first process mounted three read-only APFS containers, verified 16 file transfers (9,212,814 bytes), spawned the executable as PID 2, read its stdout and waited for the child. The [camera and emulator](gallery.md#running-apples-vm_stat--run-36) show the same status 0, 16,384-byte page size and all three expected field names. The first process drew the result. This test does not launch SpringBoard.

The serial fixture recorded 1,247 output bytes. XNU warned that the `host_statistics64` count from vm_stat exceeded its expected count (104 versus 62). This test checks the program’s output format and exit status. It does not establish that its counters are accurate. The emulated phone produced the same framebuffer and reset after 51.2 seconds.

Fastboot accepted the temporary image at 03:31:57.003 UTC. The same Pixel returned to Android TP1A.221005.002.B2 on slot A at 03:33:27.681 UTC (90.68 seconds). The ramdisk contained 10,069 traced blocks. The loader restored the complete 60,555,264-byte md0 from 38,775,248 bytes. The host compared every restored byte. XNU had no UFS driver.

* XNU SHA-256 `e00002f1af4d89e0d6da932708428b06db5bf3e14ee38fd8b064e8708afc3373`
* Reconstructed md0 SHA-256 `441e4cfca84e8ef992cbc9f0403aaa32cbbcac4fb7ce7c541f3c7d986fbebea0`
* ARM64 Image SHA-256 `b097ba702d6f650edab5dc00f301b16bc37af5f2c738e663dbc2f41520198f90`
* Android container SHA-256 `3adaee9601f78272f23d5f0438b5a9688c2cd42f9ae66407f619cd89c5faeb6c`

## 2026-12-27 · Attempt 37 · External RAM disk rejected

The bootloader reported a maximum download of 0x10000000 bytes (256 MiB). QEMU delivered a synthetic 176 MiB initrd to a placement probe and verified 45,056 page markers. The Pixel accepted the 180 MiB download but rejected the temporary boot with `Error verifying the received boot.img: Buffer Too Small` at 03:40:51 UTC. No probe ran on the phone, so there is no matching camera frame. The host requested a normal reboot. ADB verified Android on slot A at 03:41:18.704 UTC. The transfer ceiling alone does not establish a usable boot image size.

## 2026-12-27 · Attempt 38 · Bundled Linux handoff

A temporary 64 MiB Android boot image carried a small Linux system with no UFS driver, built from Google's `android-msm-coral-4.14-android13` kernel revision `6ef255005cea`. Its only program was a RAM loader carrying run 35's ARM64 Image. The VM passed a test kernel the device tree through kexec and rejected a non-Coral tree in the production build. The phone restarted before the expected test frame was observed. Fastboot acknowledged boot at 03:46:57.279 UTC. ADB confirmed Android on slot A at 03:47:43.618 UTC. The 46.34-second interval does not establish XNU entry.

## 2026-12-27 · Attempt 39 · Linux startup checkpoint

The diagnostic in the temporary Linux kernel displayed [LINUX PANIC](photos/relay-39.png) before the PID 1 marker. The 64 MiB container SHA-256 was `ca2470cfe79433d026f558d88b637d1bfd97e93c6a60224a1f89df3c1fca481c`. Fastboot acknowledged the image at 03:49:39.337 UTC. Android completed its automatic restart at 03:50:24.687 UTC, 45.35 seconds later. This locates the failure in the transfer stage, before the XNU handoff.

## 2026-12-27 · Attempt 40 · Linux device-frequency failure

The [camera](photos/relay-40.png) showed the Linux init task exiting during `devfreq_dev_release`, with `__list_del_entry_valid` on the stack. In this kernel revision the failed governor path deletes the node before unregistering the device, whose release callback deletes the node again. The failure occurs before our userspace program starts. The boot request completed at 03:51:07.461 UTC. Android returned at 03:52:07.021 UTC (59.56 seconds) on the original slot.

## 2026-12-27 · Attempts 41–43 · Preserving the firmware display

With the device-frequency cleanup corrected, attempts 41 and 42 used the same 64 MiB temporary image (`30af056303335388d2008e8c901b93577a6d8433fd511065b48df3a41d2a22bb`). The camera saw Linux start, then the screen went dark on attempt 42. Attempt 43 retained the bootloader's regulator requests during Linux startup. The display stayed lit on the initial Linux frame. None of these observations established that PID 1 or XNU had started. Android returned on the original slot after each attempt.

| Attempt | Fastboot acknowledgement, UTC | Verified Android, UTC | Elapsed |
| --- | --- | --- | ---: |
| 41 | 03:52:28.274 | 03:53:34.002 | 65.73 s |
| 42 | 03:55:00.082 | 03:56:39.593 | 99.51 s |
| 43 | 03:57:04.555 | 03:59:46.321 | 161.76 s |

## 2026-12-27 · Attempt 44 · Linux driver checkpoint

This test removed the Linux firmware helper fallback. The initial device-driver marker appeared, but the once-per-second clock did not become visible. Fastboot acknowledged the temporary boot at 04:01:12.904 UTC. Android returned at 04:04:03.070 UTC (170.17 seconds). The long delay persisted without a firmware helper.

## 2026-12-27 · Attempt 45 · Late driver initialization

The [rotating trace](photos/relay-45.png) reached `PANEL_LATE`, entry 515, after `clear_boot_tracer`. The next callbacks in this build handle unused clocks, the Qualcomm bus and regulator cleanup. The SM8150 bus proxy holds bandwidth for both MDP display ports. This photo identifies the last visible callback, without establishing which subsequent code ran. Fastboot acknowledged the image at 04:04:24.080 UTC. Android completed startup on slot A at 04:07:14.028 UTC (169.95 seconds).

## 2026-12-27 · Run 46 · Linux to XNU in RAM

The bootloader accepted a 64 MiB temporary image. The Linux relay retained the SM8150 display bus proxy request during late initialization, checked the live Coral memory map and passed the original [run 35](#2026-12-27--run-35--updated-ram-boot-profile) ARM64 image and device tree through kexec. The [phone photograph](photos/relay-46.png) confirms that XNU ran the file check. All 15 matches passed across three read-only mounts on iOS 27.2.1, build 24B156. Boot core 7 and CPU mask 255 were visible. Neither kernel used the phone's UFS device.

The Cortex-A76 Linux VM independently checked FDT delivery through kexec using a small test program. The second stage's own checks used the same QEMU image as run 35. These are separate simulations. The Pixel ran the combined image. This run bundled the payload with Linux and did not test a second USB transfer.

Fastboot acknowledged the boot at 04:07:35.584 UTC. ADB verified the same Pixel, Android TP1A.221005.002.B2 and slot A at 04:09:09.870 UTC, 94.29 seconds later.

* Linux Image SHA-256 `2159449988597c1ea2d4d970c4db4de0e17e57f118cb80a092903a4c53058558`
* Linux initramfs SHA-256 `894b6aa7ff16239a06eff8415dec783e479237d1cfb040518afecd214f6e0db8`
* ARM64 second stage SHA-256 `5852c0e7700357520b0720654480a74c03c73cf2b8efcda05cbddd7c7846d7c9`
* Android container SHA-256 `c0243e4149fd9f6200cc84d4e6526a918c09b6c9c949406f178f1bb283984267`

## 2026-12-27 · Run 47 · Second stage over USB

Fastboot acknowledged the 64 MiB relay at 04:10:32.144 UTC. The USB receiver appeared at 04:10:52.965 UTC. The host checked its protocol identifier and exact requested length. It sent 46,955,144 bytes and received confirmation at 04:10:54.296 UTC (1.24 seconds of transfer). The [first photo](photos/relay-usb-47.png) shows the digest match and handoff. The [second photo](photos/system-usb-47.png) shows all 15 matches, three read-only mounts, CPU mask 255, boot core 7 and no error under XNU. The original second stage ran its file test only. ADB verified stock Android on slot A at 04:12:18.656 UTC (106.51 seconds).

* Linux Image SHA-256 `2159449988597c1ea2d4d970c4db4de0e17e57f118cb80a092903a4c53058558`
* Linux initramfs SHA-256 `ec8588c0b17f314db3dfdb5ecece5db1ff55316125d25540630e9036f37df35f`
* USB second stage SHA-256 `5852c0e7700357520b0720654480a74c03c73cf2b8efcda05cbddd7c7846d7c9`
* Android container SHA-256 `7ef2a2e0896917d6f0a27d1e6b7b07c2b715f00d2fd7729354dcab50faae0486`

## 2026-12-27 · Run 48 · 347 MiB in RAM

A 64 MiB first boot contained Linux and the XNU Image. After boot, the receiver accepted a 363,937,792-byte disk in 9.37 seconds. The 84,139 included APFS blocks came from the iOS 27.2.1 Cortex-A76 startup and utility traces. The host compared each block to the three source containers and verified the complete resident disk. The relay checked SHA-256 and placed md0 at `0xc8000000`. The Coral shim checked the disk's position before writing the kernel. The utility needed only a subset of those blocks.

Both [the phone and the Cortex-A76 simulation](gallery.md#ram-disk-above-the-bootloader-limit--run-48) displayed three read-only mounts, 16 matches, PID 2, wait status 0, page size 16,384 and three recognized labels. The simulated phone reset on an absent disk, rejected three placement conflicts and matched the serial fixture's frame. The actual Pixel boot request completed at 04:18:31.518 UTC. The USB transfer was acknowledged at 04:18:53.557 UTC. Android returned on the same build and slot A at 04:20:25.020 UTC, 113.50 seconds after the boot request. XNU used no UFS driver and this test did not run launchd.

* Android container SHA-256 `97132bcb1c4cb29fea14cf9297507eeed73440f1bb5ed37affcbd5fdeff6bdad`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `bada2108dd83ef83259962728794317ec724e5cb578a3da8bbc10f60c46bdafe`
* USB md0 SHA-256 `baef460c2b60e56fd24211e47c6ef0925a990cc703571cb46f535568a8f8ed28`

## 2026-12-27 · Run 49 · Timed startup

The 64 MiB temporary relay started at 04:32:24.906 UTC. It verified the 1,674,756,096-byte RAM disk at 04:33:21.738 UTC after 43.04 seconds of transfer. The phone progressed from the relay to a scrolling text console. The camera could not resolve individual launchd messages and observation was interrupted before reset. No Apple logo or SpringBoard result is confirmed on the phone. Android completed boot on slot A at 04:38:07.099 UTC, 342.19 seconds after the boot request.

The [startup profile](relay.md#timed-launchd-trial) moves the 180-second reset into XNU so PID 1 can run the original launchd. The disk contains 404,160 APFS blocks from the 24B156 System and Cryptex containers. An earlier VM trial missed block 2,824,991. The revised disk combined full startup and utility traces, a four-block margin and blocks 2,824,735 through 2,825,247. Missing reads remain errors.

The serial Cortex-A76 fixture logged three read-only mounts, all 15 file matches, the Darwin Bootstrapper banner, cache delivery and completion of early boot. It reset at 180.63 seconds. The A76 fixture with the exact phone Image reset at 180.40 seconds. Its framebuffer changed and the surrounding guard pages stayed intact. These are separate observations from the phone.

* Android container SHA-256 `51408b1c1a9e841e0d4801dc8a302ef96e11329a306d6b4328468cdae7c5b2b1`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `0240be8bf2023e980281d40f574bb67d9d173728c8c3baf967e17ce10e4aa102`
* USB md0 SHA-256 `1734206d549e312487c7ef8c5c855215eb793d353d3245b71701ac30b9e9cc23`

## 2026-12-27 · Run 50 · Apple launchd on the Pixel

The same 24B156 disk ran with a new [startup console](relay.md#reading-the-startup-console). The 64 MiB temporary boot completed its fastboot handshake at 04:45:01.452 UTC. The relay acknowledged all 1,674,756,096 bytes at 04:45:58.717 UTC after 42.99 seconds of transfer. At 04:47:20 UTC the Pixel displayed 15 of 15 OS files, the launchd banner indicator and zero missing APFS reads. The indicator requires a Darwin Bootstrapper message from Apple's launchd. Neither a file check nor the test process announcing its next exec can set it.

The phone reported cache delivery and early boot completion. At 72 seconds it showed SpringBoard PID 31. At 76 seconds it also showed backboardd PID 65, 78 processes and three missing reads. By 82 seconds the SpringBoard row was empty. At 112 seconds both rows were empty, the process count was two and the missing-read count was 27. The first missing block, 3,737,499 in the OS Cryptex, was absent from the sparse table. That establishes an I/O error. It does not identify which service requested the block or why the two processes disappeared.

No Apple logo or interactive SpringBoard was observed. Android completed boot on the same build and slot A at 04:50:44.616 UTC, 343.16 seconds after the request. The phone used no internal storage driver under XNU.

The eight-core Cortex-A76 fixture used the same ARM64 Image and disk as the phone. The test read the displayed glyphs at 65 seconds and checked memory guards before the scheduled reset at 180.44 seconds. A separate run inspected the guest log after the reset request and found the Darwin Bootstrapper banner and successful cache delivery, with no missing reads.

* Android container SHA-256 `a5f7b808b160882ce8d0310439fc669cd991ae94edd0e73b6f28cb0139b9dccd`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `75d57d26cad994d238f0591332007f27c6a701ca3baa57e61bb4d81acdbf1b0c`
* USB md0 SHA-256 `1734206d549e312487c7ef8c5c855215eb793d353d3245b71701ac30b9e9cc23`

## 2026-12-27 · Run 51 · Wider APFS coverage

The temporary relay boot request completed at 04:55:53.996 UTC. The Linux relay verified a 1,868,595,200-byte RAM disk at 04:56:56.357 UTC after a 47.94-second transfer. XNU and the open first process were unchanged from run 50.

The disk retained all 404,160 previous source blocks and added 47,325. It used an eight-block margin around the same A76 traces, the original range around 2,824,991, a range of 8,193 blocks centered on 3,737,499, another 2,049 around 1,979,798 and the complete 16 MiB App Cryptex. A longer A76 trial had requested 1,979,798. All 451,485 included blocks matched the original containers.

On the Pixel the relay still displayed `LOADING IMAGE` five minutes after USB verification. The camera never showed `ENTERING XNU`. The operator restarted the phone. ADB confirmed the original Android build and slot A at 05:03:00.045 UTC. The machine was last seen inside the Linux loading stage. The precise reason for the delay is unknown.

A separate Cortex-A76 guest ran the same disk with a serial console and a 2,400-second observation window. Its [paired early boot frame](gallery.md#apple-launchd-completes-early-boot--run-50) shows backboardd at 369 seconds. The first missing read was block 3,612,923. That frame records a VM result only for this disk. The corresponding handset result came from run 50.

* Android container SHA-256 `40641ee58e58a9379001c8c9d36c48663d30423c2cc34dcd735bc4fa9c95fbce`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `09ef1cdbad02f3d124fb65f14ba1042b8f20d26899ed11a8a903b13120a3d75a`
* USB md0 SHA-256 `851867dd2a7e3d4ff53b9411cb715e5d13c8987c63298ed175f246ddbbd32eeb`

## 2026-12-27 · Run 52 · Packed RAM disk

The host checked 607,452 original 4 KiB APFS blocks (2,488,123,392 bytes) against the three 24B156 source containers. The [packed disk](relay.md#packed-resident-blocks) took 1,506,426,880 bytes including the stage, index and padding. It retained every run 51 block, increased the trace margin to 32 and covered additional missing reads from longer A76 trials, including 3,612,923 and 3,704,423. The open stage and the 180-second XNU timer were unchanged.

The serial A76 guest mounted the disk, passed the 15-file inventory and reached the launchd banner. The A76 phone fixture ran the exact second stage and recorded cache delivery, zero missing reads and a reset at 180.71 seconds. In a separate Linux VM, a deliberate stall with a shortened three-second timer triggered a reboot. The on-device loader timeout is four minutes.

The Pixel acknowledged the 64 MiB temporary boot at 05:05:12.254 UTC. The USB transfer took 38.66 seconds. Verification completed at 05:06:06.085 UTC. By 05:06:37 UTC the display had advanced past the run 51 stop to `ENTERING XNU`.

The handset displayed 15 matches, launchd and successful cache delivery, followed by early boot completion. SpringBoard PID 31 and backboardd PID 65 were both present at 72 seconds. Both remained present at 112 seconds with zero missing blocks. The first missing read had appeared by 124 seconds at OS Cryptex block 3,157,391. The host confirmed a zero entry for it in the table. At 132 seconds the phone showed 106 processes, six missing reads, SpringBoard PID 31 and a different backboardd PID, 144.

The bootloader warning was visible by 05:09:20 UTC, earlier than the 180-second XNU deadline. The camera did not show an Apple logo or home screen. Android returned to the original build and slot A at 05:09:38.123 UTC, 265.87 seconds after the fastboot request. Both Android boot reason properties reported `watchdog`, which was also the case for earlier timed resets. The reason for the early restart is unresolved.

* Android container SHA-256 `caf9b0d9b272bae9219f1021052c6ed7c7f492b2d766a391736b39d743ae2cab`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `219dcb07bee4257555349f512bf8ae2c8041308143182044f3f4d13843539c90`
* XNU SHA-256 `4b0bb09ec84a8d578cef91be7260f3d9238b66c3840ce3b6be9a38f084bbcada`
* USB md0 SHA-256 `9697c63a93633519798da837b6d7b96a95b0a56c587ef37106cd9323df21d765`

## 2026-12-27 · Run 53 · Startup diagnostics

The [startup console](relay.md#reading-the-startup-console) now reports up to six distinct missing blocks and a reset reason when available. The 24B156 disk retained every run 52 block. A 40-block trace margin and a range around 3,157,391 brought the total to 656,921 blocks. An independent reader compared all of them to the source and rejected all 3,119,079 absent offsets.

The serial Cortex-A76 guest mounted the three read-only volumes, matched the 15 files, reached the Darwin Bootstrapper banner and reset after 183.33 seconds. The A76 fixture with the phone Image reported cache delivery, zero missing reads and a visible `TIMED RESET` at shutdown after 182.64 seconds. The memory guards remained intact.

The Pixel accepted the temporary 64 MiB boot at 05:20:11.953 UTC. The relay verified 1,635,155,968 bytes over USB in 41.95 seconds and acknowledged them at 05:21:08.359 UTC. The phone showed `ENTERING XNU` by 05:21:11 UTC.

At eight seconds the handset reported the 15 file matches and launchd. At 56 seconds it showed cache delivery and early boot completion. At 72 seconds it showed SpringBoard PID 31 and backboardd PID 65. The same IDs were visible at 130 seconds, with 102 processes and no missing reads. Run 52 had already missed a read by this point.

The first missing read appeared at 132 seconds. The last sample showed 136 seconds, 103 processes, SpringBoard PID 31, backboardd PID 65 and four missing reads. The display then changed to `XNU PANIC`. The host verified a zero entry in the packed index for each of the four reported blocks.

| Container | Missing 4 KiB blocks in the combined disk |
| --- | --- |
| System | 1,111,544 and 1,875,598 |
| OS Cryptex | 3,212,831 and 2,456,775 |

The panic marker establishes that XNU panicked before the scheduled reset. It does not establish a cause or connect the panic to the read errors. The camera showed no Apple logo or home screen. Android returned automatically to the original build on slot A at 05:24:47.261 UTC, 275.31 seconds after the temporary boot request.

* Android container SHA-256 `fc8f1ead0d2b2775cb3d23f36ab7ae95583f5638165e0ebdf86a28cc2de4847d`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `515277850c72f982540e7f9ef673003a3254abddd0989d211f02e87c8ccf8f73`
* XNU SHA-256 `01d8921efadf3f3192d0a59d68f6ee16e9ae32cc7ef4410ec6ee2bb2245b0dec`
* USB md0 SHA-256 `ed9762ce4b6caed7ae15c53ba26be1e2cf7272ae6d719c094d786b158c5327b9`

## 2026-12-27 · Run 54 · LZ4 HC and panic location

The packed disk kept all 656,921 blocks from run 53. A 44-block margin and a 6,145-block range centered on each of the four missing blocks brought coverage to 686,680 of 3,776,000 blocks. An independent C reader matched every included page against the combined 24B156 disk. All 3,089,320 absent offsets returned errors.

The same pages took 1,722,286,080 bytes with the default encoder and 1,651,785,728 bytes with [LZ4 HC](relay.md#packed-resident-blocks). Both measurements include the stage, table and padding. The XNU disk reader stayed unchanged.

The [startup console](relay.md#reading-the-startup-console) can now recover a source location and task ID from a bounded panic record. A host test read a previous Cortex-A76 panic and identified line 585 of `recount.c`. That record came from a separate guest.

The serial Cortex-A76 guest saw the Darwin Bootstrapper banner and cache delivery, then reset after 182.79 seconds. The first check of the phone Image ended before the host could inspect the final screen. The same Image and disk ran again with QEMU set to pause at reset. At 182.39 seconds the host verified the `TIMED RESET` label, 15 file matches, the launchd banner indicator, cache delivery, zero missing reads and intact memory guards.

The Pixel accepted the 64 MiB temporary boot at 05:35:33.171 UTC. The relay verified the disk in 42.49 seconds and acknowledged the transfer at 05:36:29.055 UTC. The camera showed `ENTERING XNU` at 05:36:39 UTC. The startup console showed 15 matches and the launchd banner at six seconds.

At 78 seconds the Pixel displayed SpringBoard PID 32 and backboardd PID 65. At 134 seconds it still showed both IDs, 102 processes and no missing reads. Two seconds later the counter showed three missing reads. At 138 seconds it showed eight missing reads, six distinct block IDs and 104 processes. All four omissions from run 53 were present in the new disk. The six displayed IDs differed from those four.

The screen reported `XNU PANIC` and `TASK PID 143` with no recognized source line. Both service IDs were present in the last sample. There was no visible iOS frame. Android completed its automatic restart at 05:40:10.151 UTC on the original build and slot A, 276.98 seconds after the request.

The short A76 trial only exercised the beginning of launchd startup. The new `pixel-reset` check repeated the phone Image test and verified the final console and guards after 182.29 seconds. Neither guest result rules out later missing reads on the phone.

* Android container SHA-256 `b314b162c8c75ad32aebb48a0ce57b847136c7a15feb26a25bd5dcdaebc97b22`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `8b11818b8104d8316cd8460a66070d8064aee0135faa30a9eb2cd71f58ad17cd`
* XNU SHA-256 `7f25cab8839b6fd81b862a087a3caef92df523f97dab9a1397d69711da7db3d8`
* USB md0 SHA-256 `36ba05fcd755aa0a33e6b3487f9d9730aca71cae0b15f19ec421749b7df0d2cf`

## 2026-12-27 · Run 55 · Measuring the startup disk

The first 99,670 distinct backing pages from the [full-disk trace](trace.md), its resident seed, four earlier A76 traces and known phone and VM omissions yielded 359,170 distinct 4 KiB pages. The packed size was 849,526,784 bytes. That figure describes the observed reads only. Startup can request other pages.

This test included the complete data streams behind 15 previous omissions, including shared cache files and compressed resource forks. It used no blanket margin. The result was 604,873 pages in 1,500,839,936 bytes, about 144 MiB smaller than run 54. A separate C reader matched all included pages to the original 24B156 disk and returned errors on the remaining 3,171,127 offsets.

The short eight-core Cortex-A76 check used the phone Image and disk. At 32.15 seconds of host time, the guest had matched 15 files and logged the Darwin Bootstrapper banner. The 180-second timer was armed, the memory guards were intact and no reads had failed. This check ended before cache delivery.

The temporary boot completed its fastboot handshake at 06:08:06.374 UTC. The relay acknowledged the disk at 06:09:02.387 UTC after 38.55 seconds. The phone displayed `SHA256 OK` and `ENTERING XNU`.

Meanwhile an extended A76 run with the **run 54** disk recorded its first 1440 × 3040 BGRA swap after 2,238 seconds of host time. The sampled image showed a gray startup bar on black. The VM had missed block 2,559,175 in shared cache file `.11` before the swap. Run 55 already contains that block. These timings came from software emulation with a longer reset timer.

On the Pixel, the startup console showed all 15 files and launchd at four seconds. At 54 seconds it showed cache delivery, early boot and zero missing reads. At 76 seconds it showed SpringBoard PID 107, backboardd PID 65 and nine missing reads. SpringBoard disappeared by 78 seconds. At 82 seconds launchd reported repeated SpringBoard crashes, both process rows were empty and the counter had reached 28. At 100 seconds it reported runningboardd crashes, two processes and 29 missing reads.

All six visible block numbers were absent from run 55 and present in run 54. They belong to four other shared cache files. A disk covering the earlier guest traces and all previously identified files can still drop pages used by the phone. Neither the timing nor the file names prove which failure caused the shutdown. No iOS frame appeared.

The Pixel displayed `TIMED RESET` at 06:12:44 UTC. The last sample showed 178 seconds and 29 missing reads. Android completed boot on the original slot A at 06:13:13.293 UTC, 306.92 seconds after the request.

* Android container SHA-256 `dd262f28e99e288cdc91273b3ed7cb95163e341b89d651ecdde6d8734f1d59c1`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `c1e1cfcebd1a4bd1bc5d09ac6e8e89ebb1271a6d3b58fe3cea0b557b9249271c`
* XNU SHA-256 `ce8731b79b90301958ecf2584a8aa81ea57f4a00dea7c10d6fcfc178efd916d3`
* USB md0 SHA-256 `fd09406c7ee5ace965f3787b93d4cfe25990926bc232ec0f8c7c4f2daffbf5aa`

## 2026-12-27 · Run 56 · watchdogd exit

The Pixel used the same XNU and 4 MiB startup stage as run 55. The disk retained all 686,680 pages of run 54 and added the measured omissions, the rest of the affected System file streams and complete 16 KiB cache pages for the recorded faults. A separate reader compared all 688,051 pages with the original disk and rejected the other 3,087,949 offsets. A second build using [the previous disk as a base](trace.md#keep-pages-from-an-earlier-phone-disk) produced the identical 1,657,356,288 bytes in 11.1 seconds, including source comparisons.

The exact phone Image and disk reached launchd in the short A76 check. The guest reported no missing reads. The Pixel accepted the 64 MiB temporary boot at 06:14:11.870 UTC and verified the disk at 06:15:09.389 UTC after 43.05 seconds of transfer. At four seconds the phone showed 15 file matches and the launchd banner. At 56 seconds it showed cache delivery and early boot. Samples from 70 through 130 seconds showed SpringBoard PID 31 and backboardd PID 65. The last sample showed 104 processes and zero missing reads.

The phone displayed `PANIC PROCESS EXIT`, `SITE 3382170`, `TASK PID 142` and `WATCHDOGD`. The index in the matching unstripped build resolves to the call to `panic_with_options` at `proc_prepareexit.cold.2 + 0x78`. This is the [critical exit path in XNU](https://github.com/apple-oss-distributions/xnu/blob/ac9718fb1af618d5ce8678d0dc6e8a58f252216f/bsd/kern/kern_exit.c#L1990-L2048). The final APFS sample precedes the panic. It cannot rule out a read between samples. We saw no iOS frame. Android completed boot on slot A at 06:18:44.265 UTC, 272.39 seconds after the request.

The [read-through A76 guest](trace.md) stopped separately with a failed assertion in `recount.c` at line 585. Two CPU time samples differed by 2,500 ticks in the wrong direction. Run 56 included every one of its 270,595 distinct backing pages. The longer packed guest and two earlier VM traces had additional reads outside this disk. Subsequent builds check those logs as well.

* Android container SHA-256 `2345577e90327b59ae9167de6db4d0561f868c0ade5de5f3537a091f19f0f2b9`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `1306d82455a5223486981a7aec409150160537d191df94a17f2226b5ffd586bd`
* XNU SHA-256 `ce8731b79b90301958ecf2584a8aa81ea57f4a00dea7c10d6fcfc178efd916d3`
* USB md0 SHA-256 `a249f5575dec4a9975c1b3e855228716389b93dd4f2c90ec1d8398cc1b2b8691`

## 2026-12-27 · Run 57 · Software watchdog

The 24B156 daemon's launch job names `IOWatchdog`. An earlier Cortex-A76 guest recorded a trap at the lookup of the absent provider. This build registers a [software watchdog and boot-stage recorder](relay.md#watchdog-service-for-timed-boots). The timer at 180 seconds remains independent of daemon activity.

The disk kept every page of run 56. The new coverage check combined 23 traces from the same restore, 31 distinct serial omissions, 18 recorded phone block numbers and the affected extents. Filling the contiguous gaps containing measured reads added 19,312 pages. All 707,363 included pages matched the source, and the independent reader rejected the 3,068,637 absent entries. The final comparison ran at 06:28:23.118 UTC immediately before leaving Android. The two read-through VM traces then covered 270,619 distinct backing pages.

The A76 fixture with the phone Image saw the watchdog register, launchd start and all 15 files pass. The short trial paused after 32.12 seconds of host time with no missing reads and intact memory guards. Fastboot accepted the 64 MiB temporary relay at 06:28:37.932 UTC.

The relay acknowledged all 1,706,934,272 bytes at 06:29:36.388 UTC after 43.82 seconds of transfer. Linux showed load timers at 30, 60 and 90 seconds. At 06:31:36 the screen showed `ENTERING XNU`. The load finished before the four-minute recovery timer.

At 06:32:10 UTC the phone showed `02 XNU HANDOFF` and `RAM MAP CLEAR`. This marker runs after the loader has checked placement and before XNU takes control. The display remained there through 06:35:23 UTC. Neither ADB nor fastboot was available. We have no evidence of a running XNU timer, an APFS read or a daemon check-in on this trial. The operator was asked to restart the phone.

The Google logo appeared at 06:36:06 UTC. Android completed boot on the original slot A at 06:36:19.253 UTC, 461.32 seconds after the request. The boot reason was `reboot,longkey`.

* Android container SHA-256 `f41ff2602aff06008fa04d382ac337710928a0ccc887793af526a1e016d536a4`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `8041d5009a4c1893c5941c4394664aeec72480443c0129b9179e3f771cc78053`
* XNU SHA-256 `fe74d460c64c70e3ac00dc754778b236a2507d262309d87ad75f4b4750bceff4`
* USB md0 SHA-256 `bcbde925a3cfa10ea808199c1b0d2a930838faad49cab1147e9bee40249a5586`

## 2026-12-27 · Run 58 · Watchdog trial at 1,585 MiB

This run kept the Linux Image, XNU and 4 MiB stage from run 57. It retained every page from run 56 and every observed read. It removed 17,674 extra pages that had filled the remaining space between reads in the shared cache. The 689,689 included pages matched the source and the independent reader rejected every omitted offset. The resulting 1,661,992,960-byte disk still covered the latest observations from all 23 traces and all reported misses at 06:36:30.240 UTC, immediately before the bootloader request.

The A76 fixture with this phone Image and disk passed the startup screen and memory guard checks at 32.15 seconds. Its log showed both the startup reset and the software watchdog. Fastboot accepted the temporary relay at 06:36:46.839 UTC.

The relay verified the disk at 06:37:43.820 UTC after 42.68 seconds. By 06:37:52 the screen showed `ENTERING XNU`, less than nine seconds after the transfer. The previous trial took over 90 seconds at this step.

The phone showed 15 matching files at two seconds and the launchd banner at four seconds. At 140 seconds it displayed three accepted watchdog check-ins, SpringBoard PID 31 and backboardd PID 65. The missing read count went from 21 to 29 by 144 seconds. The last sample showed 104 processes and the same two PIDs. There was no visible iOS frame.

The six distinct block IDs visible in the last sample map to the resource fork of `analyticsd`, the ICU data file and four parts of the dyld cache. The count includes retries and the display held only the first six IDs. We do not know how many other distinct blocks were requested.

The Google logo returned by 06:41:21 UTC, before the 180-second timer. Android finished booting at 06:41:36.163 UTC on the original slot A. It reported `watchdog` as the boot reason. We missed the final XNU screen, so we cannot attribute the reset to a specific service or timer.

* Android container SHA-256 `7433c6af334e1eec3cef6552449c1f60bb9da959a52b6a069beaaea214ce27c7`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `bb8d1537bdae639b7a4cb9c83b6eba445d0b90523e5a441a4759d9f54fb84b60`
* XNU SHA-256 `fe74d460c64c70e3ac00dc754778b236a2507d262309d87ad75f4b4750bceff4`
* USB md0 SHA-256 `f4ea92d9dd560c48b86debfbc68044a3b6e4abb20e7576864014913353822b0b`

## 2026-12-27 · Run 59 · Covering the later A76 reads

The full-disk A76 VM opened the watchdog client at 1,164 seconds. It requested the same first absent page as the Pixel in run 58. Its backboardd PID disappeared at 1,277 seconds. After 20 check-ins, the daemon reported an expired service and XNU panicked. The driver did not identify the service. The guest made 278,881 backing reads across 273,008 distinct pages.

Run 59 retained all 689,689 pages from the previous Pixel boot. It covered the six gaps shown on the phone, including the entire resource fork for `analyticsd`. An additional eight-page request in shared cache file `.36` arrived during the first check. We rebuilt before contacting the phone and included surrounding cache pages as well. The independent reader compared all 695,703 included pages with the source and rejected all 3,080,297 absent offsets.

The A76 fixture with the revised phone Image and 1,674,231,808-byte disk passed its checks at 32.19 seconds. It saw the watchdog register, 15 file matches, the launchd banner and zero missing reads. The last comparison at 06:46:57.581 UTC verified all 23 traces, all known serial and Pixel omissions, and every page of the run 58 disk. The Pixel accepted the 64 MiB relay at 06:47:13.055 UTC.

The relay verified the disk at 06:48:09.642 UTC after 43.24 seconds. The display showed the 30-second Linux loading marker followed by `ENTERING XNU`. All 15 file checks passed at two seconds. The launchd banner was visible at four seconds and the cache had been sent at 48 seconds. The 68-second sample showed early boot complete, SpringBoard PID 32 and backboardd PID 65. The 112-second sample still showed both IDs with 79 processes and zero missing reads.

The watchdog accepted two check-ins by 120 seconds and three by 130 seconds. The last diagnostic screen, sampled at 06:51:40 UTC, showed 132 seconds, 104 processes, the same two PIDs and zero missing reads. By 06:51:44 UTC the diagnostics had given way to a [startup bar on black](gallery.md#ios-startup-bar--run-59). The bar was still visible at 06:52:23. We saw no Apple logo, lock screen or home screen on the phone.

On the first IOSurface the [framebuffer driver](../patches/0010-startup-console.patch) retires the diagnostics. The photo records the new frame. It cannot tell us whether the services stayed alive, whether later reads failed or how much of startup completed.

By 06:52:28 UTC the bootloader had returned. The timing is consistent with the independent 180-second timer. Android reported `watchdog`, which does not identify the exact trigger. The original Android build completed boot on slot A at 06:52:54.491 UTC, 341.43 seconds after the boot request. The phone required no intervention.

* Android container SHA-256 `f4f06c2308bf59c888ca67fda55dc907e9415590c17824f972e6315a7648de8a`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `67bbd9a0d848c153eedd3e9150fa29164763838dd93df1ed338a7c135f01fa14`
* XNU SHA-256 `8c398f747f5a0c0d29e12cc9fdc5c80f39d8d507acdd62fb6f5b80b00e53a61c`
* USB md0 SHA-256 `ce63c84458e327d49119c96bc9bdc42d292c2a0aae66a17d105cea6b1ce200d3`

## 2026-12-27 · Run 60 · Following the first swap

The Pixel's startup bar in run 59 appeared about 42 seconds before the test deadline. Run 60 extends the independent reset from 180 to 240 seconds. It keeps the software watchdog's initial 180-second lease and 45-second heartbeat deadline. All 695,703 original pages of the previous disk still matched their source. The only change inside the disk was to the 4 MiB launch stage, which checks the new time limit.

The diagnostic thread now keeps sampling in memory after the first swap. At the deadline or on the panic path, the kernel can reclaim the panel only if no presentation or console refresh is active. It skips the report if a writer is still active. A successful timed report stays on screen for six seconds before reset.

The 32.11-second Cortex-A76 check with the phone Image recorded the new timer, watchdog registration, launchd and zero failed reads. At 06:57:07.937 UTC the last preflight check covered all 24 traces and the recorded omissions from the VM and the Pixel. Fastboot accepted the temporary image at 06:57:23.238 UTC.

The receiver acknowledged all 1,674,231,808 bytes at 06:58:20.653 UTC after 43.08 seconds. At 06:58:56 the phone showed `ENTERING XNU`. The display switched to XNU by 06:59:38. All 15 file checks passed at two seconds. The six-second sample showed launchd.

The same disk in the longer A76 phone fixture showed a different timing issue. The 65-second check passed, but the last pre-reset sample showed two processes, no failed reads and no watchdog check-ins at 179 seconds. XNU reported `PANIC WD TIMEOUT` at the initial watchdog deadline. The harness noticed the earlier shutdown at its 225-second sample. This guest had not completed early boot. It uses the hardware timer limits, unlike the full read-through guest.

The Pixel completed early boot by 68 seconds. The console showed SpringBoard PID 31 at 70 seconds and backboardd PID 65 at 74 seconds. At 132 seconds it recorded three watchdog check-ins and no failed reads. The counter was still clear at 136 seconds. At 138 seconds it showed one omission. At 142 seconds it showed four failed reads, four accepted check-ins, both process IDs and 107 processes.

The startup bar reappeared on black by 07:02:03 UTC. This is the same visible milestone as run 59.

The bar was still visible at 07:03:28. By 07:03:32 the end report showed `PANIC WD TIMEOUT` in `coral_watchdog.h` at line 45. XNU had accepted 11 check-ins and completed seven presenter calls. Neither SpringBoard nor backboardd appeared in the 233-second sample. The missing read count reached 161, including retries. These observations do not establish why the services disappeared.

The phone's diagnostic grid held 60 distinct page numbers. The reader returned the same list at three brightness thresholds. All 60 were absent from this disk. They included shared cache pages, filesystem metadata and file streams for `deviceaccessd`, `audioaccessoryd`, `linkd` and `profiled`. There may have been further distinct requests after the grid filled. Android completed its automatic restart at 07:04:07.506 UTC, 404.27 seconds after the request, on the original slot A.

* Android container SHA-256 `f69a012d0f2066178d508082a39845b5f1ba2635745d2060451dfa49ce801460`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `94281eaf8628c7a0b6f3b2b85772ca0e1d7a31c5373c65959aafa0112435c498`
* XNU SHA-256 `db55fc50bf14cfd5f09989f668a9c2397458699600a584e2983759589a35debb`
* USB md0 SHA-256 `c4e43e49b94d32aea9df844a2804d0c5bd173d8289ffcc461d93c326edd28ff2`

## 2026-12-27 · Run 61 · Grouped startup disk

This build retained all 695,703 pages from run 60, added the 60 pages decoded from the phone and included their surrounding ranges. It also includes the remaining pages from run 57, the ICU data stream and all 55,341 distinct filesystem leaves in the local directory, stream and extent index. The expanded disk has 779,257 pages, of which 709,984 use shared 64 KiB records. The result is 1,566,638,080 bytes (1,494.06 MiB), 102.61 MiB smaller than run 60.

The [new reader](relay.md#packed-resident-blocks) returns errors for omitted pages. An independent C check compared all 779,257 retained pages against the original system disk, exercised short reads of the shared records and rejected all 2,996,743 absent offsets. The short Cortex-A76 trial with the exact phone Image reported the grouped decoder, watchdog registration, all 15 matches, launchd and no failed reads at 32.07 seconds. The final check at 07:09:52.810 UTC covered all 24 traces, including 148,810 reads from the latest full-disk guest, and all recorded omissions. Fastboot accepted the temporary relay at 07:10:11.117 UTC.

The first check-in deadline now follows the four-minute startup trial. With the older run 60 disk, a separate A76 guest reached `TIMED RESET` with zero failed reads and returned at 246.26 seconds. This repeated the case where the earlier timer had fired at 180 seconds. That fixture reached launchd, without proving the iOS graphical screen.

The relay verified the new disk at 07:11:05.604 UTC after 40.25 seconds. By 07:11:14 it showed `ENTERING XNU`, less than nine seconds after the transfer. Run 60 took over 30 seconds at the same step.

The camera showed the XNU console at 07:11:50 UTC. The four-second sample showed all 15 file matches, launchd and zero failed reads. At 50 seconds the cache was present. The same startup bar as run 59 appeared by 07:14:16 and remained visible at 07:14:52.

The bar was still visible at 07:15:49. The next frame showed `USERSPACE PANIC` with PID 1, launchd. The last two-second sample at 238 seconds still listed SpringBoard PID 32 and backboardd PID 65. The final counters showed **148 completed presentations** and **17 watchdog check-ins**. A presentation can repeat a frame. We did not see a home screen.

The panic call site (instruction index 3,391,210) resolves to `panic_kernel` in the matching XNU build. This is the userspace panic request path. It does not identify the job that failed. The disk reported 240 failed reads including retries. At four brightness thresholds, the grid yielded the same 53 distinct page numbers. All 53 were absent from the packed index. They covered shared cache ranges, the SpringBoard localization table, CommCenter and other services. We have no evidence that any particular page caused the panic.

Android completed its automatic restart on slot A at 07:16:26.107 UTC, 374.99 seconds after the boot request.

* Android container SHA-256 `e0dabcde5a4cb023500995235fbdf399693a4d090ed88fcc927877aedd12b6ca`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `be8c0b0e86387ed84d8f389ec575372082d1cbfaf69e8f06e8f19ef353e59fed`
* XNU SHA-256 `75e7685bc636a0448234c7cadd05a6105c0dbf8815d92b7ac0c507cc89f2f000`
* USB md0 SHA-256 `d6b5b43cc8e76462bdf80cb4571716cad6b1fa7af624e1c5527db74f6073aa17`

## 2026-12-27 · Run 62 · Keeping the service exits visible

Run 62 retains every page from run 61. It adds the 53 distinct numbers from that report, the complete system files that contained the misses, neighboring ranges and all remaining pages of five shared cache files (`.01`, `.03`, `.26.dyldreadonly`, `.54.dylddata` and `.77.dylddata`). A separate C reader compared all 851,146 pages against the original disk and verified that the 2,924,854 absent page numbers still failed. The disk took 1,654,816,768 bytes (1,578.16 MiB).

The new [end report](relay.md#reading-the-startup-console) puts six service exit fields above the grid and can identify the first job in a launchd critical crash report. The kernel still has its independent 240-second reset.

The exact phone Image passed the 32.14-second Cortex-A76 check with 15 matches, launchd, zero failed reads and intact guards. The 07:20:24.145 UTC preflight covered all 25 traces, including the latest guest's first 25,651 reads. Fastboot accepted the temporary image at 07:20:39.620 UTC.

At 07:21:36.367 UTC the relay acknowledged the transfer after 42.50 seconds. The phone displayed `SHA256 OK` at 07:21:37 and `ENTERING XNU` by 07:21:51.

By 07:22:23 UTC the Pixel was showing the XNU console. The six-second sample showed all 15 file matches and launchd. The console showed early boot complete at 68 seconds and both SpringBoard PID 31 and backboardd PID 65 at 70 seconds. Both IDs were still there at 113 seconds, with no missing reads.

At 127 seconds the Pixel showed 101 processes, three watchdog check-ins and no failed reads. The 133-second sample showed the first missing page. The iOS startup bar appeared by 07:24:39 UTC and remained visible for over a minute.

At 07:26:21 UTC the Pixel showed **TIMED RESET**. The 239-second sample still listed SpringBoard PID 31 and backboardd PID 65. The kernel recorded 128 completed presentations, 14 accepted watchdog heartbeats and 210 failed reads including retries. The only signalled exit in the six monitored services was `TM 61/9/20`. The watchdog killed thermalmonitord PID 61 with signal 9. The same service also had a watchdog exit in the full-disk A76 guest. This does not establish why the phone stayed on the bar. No home screen appeared.

The grid contained 54 distinct pages. The same list passed checks at brightness thresholds 221 through 243. Each page was absent from the run 62 disk. The first maps to `passd`. The others include power telemetry metadata, parts of `mediaremoted` and `corespeechd`, and pages of the shared cache.

Android restarted automatically on slot A at 07:26:55.607 UTC, 375.99 seconds after the boot request.

* Android container SHA-256 `c5c13e8b8cbb64ad83ec31e1d491c8f8d43b082413053703a77df6956349de57`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `d3a71cbb6260701f062e7e4537a108149090be5ff999b5a41f86efa6848fe516`
* XNU SHA-256 `957d31038da961b4b210484d2215147b5b3799bbcde0d54c745e5b0789695171`
* USB md0 SHA-256 `1d7850d28008416e7fcf81095238ee785dd4acaad3f4545f0a54ec252fae132c`

## 2026-12-27 · Run 63 · Seven-minute startup window

Run 62 reached the four-minute cutoff with both service IDs. This trial raises the independent XNU reset and the initial watchdog deadline to 420 seconds. After the first check-in the watchdog still expects another within 45 seconds. The Linux handoff and the separate read-through guest keep their original deadlines.

Repacking the same 851,146 pages from run 62 with [zlib groups](relay.md#packed-resident-blocks) reduced the disk from 1,578.16 MiB to 1,368.03 MiB. A host build of the kernel's libdeflate decoder checked 49,021 records and compared every retained page to the original system disk. This made room for the 54 observed omissions, the affected system files and seven further complete shared cache files (`.05`, `.11`, `.13`, `.15`, `.21`, `.25.dylddata`, `.50`). The build also includes the remaining data streams for SpringBoard.app, the launch daemon property lists and power telemetry metadata.

With these additions the disk held 980,383 original pages in 1,652,801,536 bytes (1,576.23 MiB). A separate C reader verified all pages and refused all 2,795,617 absent offsets. The exact phone Image passed the 32.10-second Cortex-A76 test with the new decoder, 15 matches, launchd, the 420-second timer, zero failed reads and intact guards. The 07:30:40.231 UTC preflight checked 25 traces, including 85,074 reads from the current guest, and all 191 observed phone omissions. The bootloader accepted the temporary image at 07:30:59.109 UTC.

The receiver verified the transfer at 07:31:55.854 UTC after 42.43 seconds. The Pixel showed `ENTERING XNU` by 07:32:12. The eight-second XNU sample at 07:32:49 showed 15 matches, launchd and no failed reads.

The phone completed launchd early boot by 68 seconds. SpringBoard PID 31 appeared by 70 seconds and backboardd PID 65 by 75 seconds. At 141 seconds the phone showed both IDs, 101 processes, three accepted check-ins and no failed reads. The startup bar appeared by 07:35:11 UTC.

The bar remained visible past the old cutoff. The next screen, observed at 07:37:30, showed `USERSPACE PANIC` with launchd as the current task. Instruction index 3,390,922 resolves to `panic_kernel` in this build. The 285-second sample showed SpringBoard PID 31 and a new backboardd PID 184. The display driver recorded 103 presentations. We did not see a home screen.

The exit fields separate two failures. The original backboardd PID 65 ended with signal 10 (SIGBUS), reason namespace 2 (signal). Thermalmonitord PID 61 received signal 9 with namespace 20 (watchdog). The kernel accepted 17 heartbeats. We cannot determine the reason for the bus error from the exit record alone.

The counter showed 400 failed reads including retries. The grid filled at 60 distinct numbers. The same list passed every threshold from 221 to 243, and all 60 were absent from the disk. They include `iconservicesagent`, `SetupAssistant.framework/budd`, `CommCenterMobileHelper`, shared cache pages and geographic data. The list cannot rule out further missing pages.

Android completed its automatic restart on slot A at 07:38:06.121 UTC, 427.01 seconds after the fastboot request. The separate A76 SMC fixture using the same Image and RAM disk reached its scheduled reset after 426.02 seconds of guest observation. It showed `TIMED RESET` and zero failed reads. That slower fixture was still on the startup console.

* Android container SHA-256 `46ba7d9e063d54a38409aff63629f793505c79db0ce63bb46af0fb9bf39ae847`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `0a002506f768ec385f01b708c288ecf148cdec92abdb2e09bd32232aa5461a97`
* XNU SHA-256 `05efecdd87b0c105941dc95a0ddd587918851e0032cd8bd8e2fb481e7edddd96`
* USB md0 SHA-256 `55842c1d4aab8e993401ad8fb7325d3494c6b4db277d88ac54640378714fd494`

## 2026-12-27 · Run 64 · Setup resources and synchronous composition

The last phone report filled all 60 slots. Run 64 retained every earlier page, added the 60 captured omissions, the complete affected system files and adjacent cache pages, and included mapped resources for Setup, PosterBoard, UIKitCore, QuartzCore and related frameworks. The kernel can display up to 120 distinct missing pages in the final report. It records the first missing page it sees in the direct context of backboardd or SpringBoard.

A [comparison with the Mi 9 port](comparison.md#mi-9-startup-on-ios-2721) identified 20 PreBoard pages still missing from the first candidate. The corrected disk covered all the file extents for PreBoard, Setup, SpringBoard, fsck and the system launchd. The loader also requested the Mi 9 software compositor setting for backboardd. The watchdog remained active. As both the coverage and rendering setting changed, this test cannot isolate their individual effects.

A host compression pass used a smaller zlib stream where available, retaining the same V4 layout. The intermediate disk with the contents of run 63 measured 1,530.98 MiB. The expanded disk measured 1,674,428,416 bytes (1,596.86 MiB) with 998,477 pages and all 2,777,523 absent offsets rejected by the independent reader. The Cortex-A76 test paused at 32.22 seconds with the new arguments, 15 successful checks, launchd, zero failed reads and intact memory guards.

At 07:44:24.910 UTC, the last preflight covered 26 traces, including the two active full-disk guests with 274,639 and 34,445 reads, and the 251 previously recorded device page numbers. Fastboot accepted the temporary image at 07:44:43.700 UTC.

The Pixel verified the disk at 07:45:41.184 UTC after 42.99 seconds of USB transfer. By 07:46:18 the screen showed `LOADING 30 S` and `ENTERING XNU`. The first full-disk guest finished during the transfer. A new comparison covered all 278,568 of its backing reads, including 272,745 distinct pages. Its watchdog reported an expired backboardd service with zero missing reads.

The Pixel was showing XNU by 07:46:58 UTC. At four seconds the diagnostic panel showed all 15 file matches, launchd and no failed reads.

The phone completed early boot by 66 seconds. SpringBoard PID 31 appeared by 70 seconds and backboardd PID 65 by 72. At 132 seconds both were present and no reads had failed. The startup bar was visible at 07:50:55 UTC and still on screen at the five-minute mark. We saw no interactive interface.

At 07:52:17 UTC the phone showed **PANIC WD THERMAL**. The last sample at 317 seconds showed the original SpringBoard and backboardd IDs, 192 completed presentations and 20 accepted watchdog check-ins. The report came from watchdogd PID 56. Its first failed check-in named thermalmonitord. The exit field `TM 61/9/20` recorded the watchdog killing thermalmonitord PID 61. This identifies a service timeout. It does not establish a high temperature or identify a missing sensor.

The 252 failed reads including retries reduced to 37 distinct absent pages. The grid decoded identically at all thresholds from 224 through 243. All 37 mapped to file extents, including the dyld cache, installd, contactsd, deleted and PlugInKitDaemon. Neither UI process registered a direct failed read. The disk already covered all 63 mapped pages of thermalmonitord, all five of its N104AP configuration and all 70 of backboardd. This check leaves open the possibility of missing shared resources.

Android completed its automatic restart on slot A at 07:52:52.833 UTC, 489.13 seconds after fastboot accepted the image.

* Android container SHA-256 `8f8db69309c07713e0f17f54c6660e05f2de3a8a3bdd0e45fa184b999e56683d`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `0a0d904cab4be19a7e63a23fe639f38f510c662c54b6139934a6c454709d45be`
* XNU SHA-256 `2160df515efe1ec0c430ff816ad72a00e85ffbcd60d1105413c9b5db764e5cd0`
* USB md0 SHA-256 `1b946757d38830184577cd91f0649ef3aa6bc17e6e86edece8fc61dc898124ee`

## 2026-12-27 · Run 65 · Reading the thermal report

Run 65 kept the run 64 disk and the same rendering setting. Another 508 pages covered all 37 reported omissions, the affected regular files, adjacent cache pages and four thermal notification resources. The resulting disk held 998,985 pages in 1,676,328,960 bytes. An independent reader matched every included page and rejected all 2,777,015 absent offsets. The 32.2-second Cortex-A76 test reached launchd, matched all 15 file checks and had no failed reads.

The [thermal report](relay.md#reading-the-thermal-report) separates the SoC temperature from the iOS service timeout. The watchdog and the independent seven-minute restart stayed active. At 07:59:55.488 UTC the final preflight covered 26 traces including 221,054 reads from the active guest, plus all 288 distinct pages identified in earlier phone reports. Fastboot accepted the temporary boot image at 08:00:13.814 UTC.

The receiver acknowledged the disk at 08:01:10.195 UTC after 43.05 seconds of USB transfer. We observed `SHA256 OK`, `LOADING 30 S` and then `ENTERING XNU` by 08:02:01.

The second stage reached XNU at 08:02:33. A private diagnostic photo of the six-second sample showed 28 valid TSENS inputs, a hottest reading of 43.4 °C and a sampled peak of 43.8 °C. The phone had passed the 15 checks and started launchd. Early boot completed by 58 seconds. At 68 seconds the console showed SpringBoard PID 32 and backboardd PID 65, with zero failed reads.

At 140 seconds the phone reported 104 processes, three watchdog check-ins and no failed reads. The startup bar appeared by 08:05:01 UTC.

The separate full-disk Cortex-A76 guest with service tracing used the preceding graphics configuration. All 277,745 backing reads, covering 272,038 distinct pages, were present in run 65. Thermalmonitord reached the I/O Registry and [queried six absent providers](comparison.md#service-supervision). The guest watchdog killed the initial backboardd and thermalmonitord processes and later named backboardd as the expired service.

On the Pixel the bar was still visible at 08:07:32 UTC. The final report appeared by 08:07:39. The last sample at 302 seconds showed SpringBoard PID 32, backboardd PID 65, 197 presentations and 20 watchdog check-ins. The watchdog killed thermalmonitord PID 61 and named that service in the panic.

The report showed **`MISS TG0B TG0V MIC2 PRS0 TP1A+`**. The console displays the first five matches in its own table order. The plus sign means the list was longer or contained an unknown token. All 28 chip sensors still returned valid data. The hottest was 54.3 °C and the sampled peak was 54.6 °C. Reading the chip sensors alone does not supply the iPhone-specific inputs requested by the daemon.

The expanded grid identified 70 distinct absent pages among 518 failed reads including retries. All 15 thresholds from 226 through 240 gave the same list. Of these, 37 were application Info.plist files and 21 were shared cache pages. The remaining twelve include eight other file extents and four pages outside the file extent map. No failure was recorded directly in the context of the three monitored readers. Asynchronous reads can run in other contexts.

The phone returned to stock Android on slot A at 08:08:14.821 UTC, 481 seconds after fastboot accepted the image. The screen did not advance to Setup or an interactive home screen.

* Android container SHA-256 `7f975a9e820f43ef0d3d263dc901c6c9b6076bce8e6d235b63ce9858aef68ca6`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `bc60ad05e74834b7cffd4a22cd145fcb4c7b3b5be61a42b61606e122718c0b61`
* XNU SHA-256 `1bb10d1e72b4fb97739658433479d5ab2cb7b83c7cfa193067676aae038c48b4`
* USB md0 SHA-256 `94029bd601f4e81e0e1f874b6530979e6573ea27f02ef5192436f96c741b9704`

## 2026-12-27 · Run 66 · Battery gauge on SE7

Android exposed the Maxim gauge at address `0x36` on the controller at `0x89c000`. Before the trial the Android gauge reported 4,406,875 µV and 31.9 °C. These were reference observations. No Android readings are carried into XNU.

The [read-only gauge test](relay.md#pixel-battery-gauge) checks the actual machine and device tree before requesting the SE7 clock. A failed sample stops the test and withdraws any battery service. The new thermal panic report preserves the full bitset of recognized sensor names as well as the five readable labels.

The RAM disk retains all run 65 pages. The host recompressed the existing V4 groups and added 3,362 pages. They include all 70 omissions, application property lists and gaps in affected cache extents. The disk measured 1,680,474,112 bytes (1,602.625 MiB). An independent reader matched all 1,002,347 pages and rejected all 2,773,653 absent offsets.

The A76 test of the ARM64 image paused at 32.21 seconds. It verified the 15 file checks, launchd, zero failed reads, intact guards and the 420-second timer. The final coverage check at 08:16:57.663 UTC included 27 traces, all 358 earlier phone page IDs and 79,938 reads from the current full-disk guest. Fastboot accepted the temporary image at 08:17:13.571 UTC.

The receiver acknowledged the transfer at 08:18:11.102 UTC after 43.19 seconds. The screen showed `SHA256 OK`, `LOADING 30 S` and `ENTERING XNU` by 08:19:01 UTC.

The Pixel reached XNU at 08:19:45 UTC. At eight seconds it showed 15 matches, launchd, 28 valid chip temperature readings and `BAT ERR 4 D 960 N 0`. The wrapper vote bits were all set and the engine vote test rejected the inherited state, before a write to the clock or any transaction on the bus. The 16-bit detail field dropped the high engine bit. The error branch and the four visible wrapper bits together identify the rejected condition. The driver published no battery reading.

The Pixel completed early boot by 60 seconds. By the 72-second sample SpringBoard PID 31 and backboardd PID 65 were visible. At 137 seconds 102 processes were present, three watchdog check-ins had been accepted and no reads had failed. We saw the startup bar at 08:22:09 UTC.

At 08:24:52 UTC the phone showed `PANIC WD THERMAL`. The last sample at 301 seconds showed the original SpringBoard and backboardd IDs, 173 presentations and 20 watchdog check-ins. The 28 TSENS readings had a current maximum of 53.9 °C and a sampled peak of 54.3 °C. The battery check had stopped before the first sample.

The sensor mask `8003FFFFFFFFF7FF` represents 49 recognized names out of 50 in the N104AP table and no unrecognized tokens. The one absent name was Tarc, which the configuration exempts from the watchdog. This includes missing battery inputs, die temperature channels and peripheral sensors. One battery service cannot supply that entire set.

The 290 failed reads included retries for 32 distinct absent pages. The grid produced the same list at thresholds 222 through 243. The list included shared cache pages, calendar and finance resources, and syncdefaultsd. The application Info.plist misses from run 65 did not recur. The startup bar remained the last iOS screen. Android returned on slot A at 08:25:23.984 UTC, 490.41 seconds after the boot request.

* Android container SHA-256 `3ab0c287ca051dcb3e40c6c755237db98939a2f288042f13e5e16757995c42ec`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `b9d9036248345bb405e23a5be5697333883751c41413e69477931b2d6c3be118`
* XNU SHA-256 `0b7a7528f04c5bab05cc3e40d0e80207e61852a911f1cd32988d9e69afd63b2c`
* USB md0 SHA-256 `fe79ce0b69dc782b59c34b378698b17f84fe7f41ddae26cfabc608b5dfb5a1a9`

## 2026-12-27 · Run 67 · Retaining the relay clock vote

The previous battery test rejected an enabled serial engine clock. This test leaves the existing vote in place and checks all three clock branches, protocol, FIFO state and GSI configuration before using the bus. The host hardware model tests an inherited vote on success, a busy engine, active GSI events and a failed read.

The disk added 1,173 pages, including all 32 run 66 omissions. The independent reader verified 1,003,520 pages and rejected 2,772,480 absent offsets. The 1,683,505,152-byte disk also covered all 274,246 distinct backing pages from the completed Cortex-A76 VM run with synchronous composition. The VM lost backboardd and thermalmonitord at 1,482 seconds and reported a watchdog panic for backboardd at 1,599 seconds. It recorded no presentations or missing pages.

The short Cortex-A76 test of the phone payload reached launchd with no missing reads. The Pixel started on slot A at 99% and 31.7 °C. The RAM boot request completed at 08:29:33.642 UTC. The receiver acknowledged the disk after 43.32 seconds.

The Pixel showed all 15 checks, launchd, the cache handoff and early boot by 68 seconds. All 28 TSENS inputs were valid. The I²C transfer returned a two-byte device name of 4,353 (`0x1101`). XNU rejected this revision with `BAT ERR 13 D 4353 N 0` and stopped before reading the measurement registers. This was a successful ID transfer, with no battery data published.

At 104 seconds we saw SpringBoard PID 32, backboardd PID 65 and 79 processes. By the 144-second sample there were 105 processes, three accepted watchdog check-ins and zero failed reads. At 08:34:44 UTC the Pixel was showing the startup bar.

At 08:36:59 UTC a `USERSPACE PANIC` report named launchd, PID 1. Instruction index 3,390,330 maps to `panic_kernel`. The last sample at 283 seconds retained both original UI processes. There were 253 presentations, 17 accepted watchdog check-ins and 134 failed reads. The record shows that the watchdog killed thermalmonitord PID 61. It does not give the reason for launchd's request. The hottest TSENS input was 54.3 °C with a sampled peak of 55.0 °C.

The grid yielded the same 24 unique missing pages at thresholds 224 through 243. All were absent from the disk. They included shared cache extents, appleaccountd and nearbyd. Android returned automatically on slot A at 08:37:35.002 UTC, 481.36 seconds after the fastboot request.

* Android container SHA-256 `b1eeb38517cf8150f66a9141948091cd8ce56e5b27597432930c4a70c3139262`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `f0e0354d235045fcab91072b08711c96f284116e2dfaa5cee25f21acb9985a2a`
* XNU SHA-256 `41297b4120d39dd692d9fd42066e0b57961c80df2310a402f57563f46afd027a`
* USB md0 SHA-256 `34b34ac8d84d4c1fefb03d9401337e37ed7b5a94a11c7db5d2799fb567e28360`

## 2026-12-27 · Run 68 · Fresh data volume version

The [Mi 9 comparison](comparison.md#data-migration-on-first-start) prompted a test of a new `/private/var` made for the current build. The startup and read-through stages contain the same 73-byte binary property list with only `LastSystemVersion` set to `24B156`. Each stage verified the creation of the seven preference paths before launching the system. The new process samples distinguish DataMigrator, Setup and PreBoard. Setup, activation and the watchdog remain under iOS control.

This build also recognizes the exact gauge ID from run 67 using the MAX1720x register map. It retains all prior pages and adds 1,379 pages, including all 24 omissions from run 67 and the rest of the affected regular files. The 1,688,977,408-byte disk passed 1,004,899 independent page comparisons. The other 2,771,101 offsets returned errors. All 20 mapped pages of the DataMigrator executable were already present.

The Cortex-A76 test of the ARM64 phone payload reached launchd with all 15 checks and zero missing reads. The final comparison with the read-through guest passed at 08:39:39.907 UTC. Android reported 99% and 32.6 °C. Fastboot completed the RAM boot request at 08:39:55.703 UTC. The receiver acknowledged the disk after 44.01 seconds.

On the Pixel at 10 seconds the console reported `BAT 320 MV 4271 N 5`. That represents five samples published to the I/O Registry, with the latest at 32.0 °C and 4,271 mV. This is the first live fuel gauge reading from XNU on this phone. All 28 TSENS inputs were also valid.

At 77 seconds the console showed early boot, SpringBoard PID 31, backboardd PID 65 and zero missed reads. At 125 seconds the first absent page belonged to spotlightknowledged.updater. The next one belonged to apfs_iosd. At 237 seconds the console still showed the original two process IDs, 144 processes, 13 watchdog check-ins and 116 battery samples. It remained visible well past the first presentation seen on run 67.

The final report at 08:47:51 UTC showed `PANIC WD THERMAL`. The 300-second sample still had the two UI processes and 161 processes in total. The watchdog accepted 19 check-ins. The report showed `DM2 SU0 PB0`. DataMigrator was present in that sample. Neither Setup nor PreBoard appeared in any sample. No iOS frame replaced the console. The reason DataMigrator remained active is unknown.

The battery service had published 146 samples, most recently 32.5 °C and 4,195 mV. The final report repeated that row over the bottom of the console. The hottest TSENS input was 55.0 °C with a peak of 55.4 °C. The watchdog still named all 49 monitored inputs, including the battery. The bitset was `8003FFFFFFFFF7FF`, identical to run 66.

The 153 failed reads included 19 distinct absent pages. All thresholds from 220 through 243 gave the same numbers. They included several shared cache pages four blocks after previously observed misses. Android completed boot automatically at 08:48:25.741 UTC, 510.04 seconds after the request, on slot A at 98% and 32.7 °C.

* Android container SHA-256 `a8e3e8607886f8f6c5363b436611f2ad733836aa1010f766428880f67eeedda7`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `b445dcc3aa23da6904f9ac35fdfd4e075686559e0360e76a9cce2ac260ecd14d`
* XNU SHA-256 `60218c9a4e70bfb313dc9d39a506c5cfebc8bd06df446aac46677050a695565d`
* USB md0 SHA-256 `e61c79a9a0b1dbc927d352e4008d57e897e30dec5bb491f38fa57bee84146a47`

## 2026-12-27 · Run 69 · Reading temperature through IOHID

Run 68 published a battery temperature in the I/O Registry. The watchdog still named every monitored input on the iPhone profile. This run also offers seven polled temperature channels to an entitled IOHID client. The on-device report separates publication, opening a service and actually retrieving data.

The disk added 2,071 pages. It includes all 19 omissions, fills the corresponding gaps in cache extents, and covers the mapped files in the APFS and HID plug-in directories. The independent reader verified all 1,006,970 pages against the original disk and rejected 2,769,030 absent offsets. The transfer was 1,694,564,352 bytes.

The short A76 check of the ARM64 payload reached launchd and confirmed all 15 files and zero missing pages. The final VM coverage check passed at 08:50:25.261 UTC. The Pixel started on slot A at 98% and 33.1 °C. Fastboot completed the request at 08:50:40.317 UTC and the receiver acknowledged the transfer after 43.55 seconds.

At 78 seconds SpringBoard PID 31 and backboardd PID 65 were running. At 122 seconds the Pixel had accepted a watchdog check-in and reported zero failed reads. By 136 seconds backboardd had a different PID. A later sample showed replacement processes for both UI services. At 158 seconds the phone reported `CRASH BACKBOARDD`. The watchdog expired after shutdown had already begun.

The last sample at 198 seconds showed five check-ins and zero presentations. The original backboardd and SpringBoard both ended with signal 10 (SIGBUS). The report identified page 3,749,852 in the context of backboardd and 2,911,499 in SpringBoard. These belong to the shared cache link-edit data and subcache 28. The record ties missing reads to both processes. It does not give their faulting instructions. All seven failed reads were accounted for by five distinct page numbers. The other three belonged to subcache 30 and a SystemCustomization localization table.

The report showed `H 127/0/0`. All seven services registered. No client completed an open or retrieved a temperature before shutdown. `DM1 SU0 PB0` records an earlier sighting of DataMigrator. The battery service had 99 samples and reported 32.7 °C at 4,253 mV. The TSENS peak was 54.3 °C. Android completed boot on slot A at 08:57:38.581 UTC, 418.26 seconds after the request.

* Android container SHA-256 `de783ef927094fd31d95dbf12106b82e08bc1744d8be8f789ab5df0b1507feec`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `a6da3639ff8553cf817a8e15ba130a9c4e18920ec236a7a1d9e9b0a6f91e719f`
* XNU SHA-256 `9a518d46ee9696473f16e0d85bb5b717c7652c6feffc13085c8c7fe91d3a761a`
* USB md0 SHA-256 `b08cd01839401ad91bfac161149bf244219e74069fffccf4ecb91c093bfdb56c`

## 2026-12-27 · Run 70 · Restoring the data volume template

The previous build identified direct misses from SpringBoard and backboardd. The [data volume template](relay.md#fresh-data-volume-template) now supplies the 117 directories, ten regular files and timezone arrangement from the local 24B156 system outside the staged apps and asset payloads. The host compared the original inode metadata to the Mac mount and checked 45,106 bytes of file contents. On the A76 fixture the new stage completed both template checkpoints and all 15 standard checks before launchd.

The XNU binary is unchanged from run 69. The disk adds 2,827 pages around all five missing pages. This includes the entire mapped code segments of DialogEngine, ServiceDiscovery and SpotlightKnowledgeDaemon. The shared link-edit page recorded under backboardd intersects two compressed chunks. They include export tables of several frameworks. The page alone cannot identify which library the client requested.

The disk measured 1,699,971,072 bytes. The independent reader compared all 1,009,797 pages and rejected all 2,766,203 absent offsets. The final check included both the cold and preloaded read-through guests. Fastboot completed the RAM boot request at 08:59:54.683 UTC. The same Pixel started on slot A with 97% and a temperature of 32.9 °C. The receiver acknowledged the transfer after 43.73 seconds.

At six seconds the Pixel showed launchd and all 15 checks. At 76 seconds it had SpringBoard PID 31 and backboardd PID 65. There were no missing reads through the sample at 138 seconds. At 146 seconds the first two page numbers were in MobileActivation data and mobilerepaird. At 304 seconds both original UI processes were still present alongside 159 other processes.

The final sample at 306 seconds had 20 watchdog check-ins and zero presentations. The panel read `PANIC WD THERMAL` with `TM 61/9/20`. DataMigrator was still present and neither Setup nor PreBoard had appeared in a sample. The console stayed on screen.

For the first time, [all seven temperature channels](relay.md#polled-temperature-devices) recorded an authorized open and a successful read. The masks were `H 127/127/127`. The independent watchdog report changed from `8003FFFFFFFFF7FF` to `8003FFFFC01FF7FE`. The missing list fell from 49 names to 39. The battery entry `TG0B` and all nine `Tc0`, `Tc1` and `Tc2` entries cleared. The seven channels do not map one to one to the ten names. The report does not identify how iOS derived each value.

The battery service published 149 samples, last at 32.7 °C and 4,193 mV. All 28 TSENS inputs were valid, with the hottest at 55.4 °C. The 256 failed reads resolved to 26 distinct pages at every decoding threshold from 219 to 243. None was attributed directly to either UI process on the panel. Android completed boot automatically on slot A at 09:08:57.740 UTC, 543.05 seconds after the RAM boot request.

* Android container SHA-256 `b403ec89884a86d04035ad50d814fbfba5e17972f9bba0845125a49de4f6fd7a`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `7faa4391aec4372502fbf7d5d26df070c81be7bff17fa13bb5c7f0a3b77cce76`
* XNU SHA-256 `9a518d46ee9696473f16e0d85bb5b717c7652c6feffc13085c8c7fe91d3a761a`
* USB md0 SHA-256 `67eef93a98bda62cb23a73992db6027282a8bb9cbf7a606962cc1b1c4d290cb6`

## 2026-12-27 · Run 71 · Framework coverage

This trial keeps the kernel, stage and boot arguments from run 70. The change is entirely in the contents and packing of the RAM disk. The host [checked 101 shared cache images](relay.md#shared-cache-coverage) and filled 1,300 missing pages across seven code segments. A second pass found zero gaps in their file-backed code, data or export ranges. This says nothing about frameworks outside the selection or the rest of the link-edit data.

In all, the disk adds 1,628 pages, including all 26 unique misses from run 70, first-start resources and DataClassMigrator files. Recompressing the original groups saved 507,904 bytes. The resulting 1,702,789,120-byte disk passed 1,011,425 independent page comparisons. The other 2,764,575 offsets failed closed.

The phone payload passed all 15 checks and reached launchd on Cortex-A76 with zero missing reads. The last comparison with both full-disk guests passed at 09:11:16.735 UTC. The Pixel was on slot A with 100% battery at 32.9 °C. Fastboot completed the temporary boot request at 09:11:32.770 UTC. The receiver verified the disk after 43.77 seconds.

The Pixel showed launchd and all 15 checks at four seconds. SpringBoard PID 31 appeared by 70 seconds and backboardd PID 65 by 74 seconds. There were still no missed reads at 144 seconds. At 150 seconds the first absent page was in the compressed data of identityservicesd. Three more reads were each one 16 KiB page past earlier misses in HybridSearch, IMDaemonCore and CalendarLink. At four minutes both original processes were present, with 149 processes in total and 13 watchdog check-ins.

The last sample at 307 seconds showed the same UI processes and zero presentations. After 20 watchdog check-ins the panel reported `PANIC WD THERMAL`, `TM 61/9/20`, `DM2 SU0 PB0` and `H 127/127/127`. The bitset `8003FFFFC01FF7FE` again identified 39 missing inputs. The on-chip peak was 55.8 °C and the last of 153 battery samples was 33.0 °C at 4,180 mV.

The display recorded 153 failed reads. The 24 distinct numbers decoded identically at thresholds 222 through 243. The full-disk comparison also failed to show an iOS frame, though it named a different expired service. The observations leave the cause of the missing first presentation open. The Pixel returned to Android on slot A at 09:20:40.917 UTC, 548.14 seconds after the request.

* Android container SHA-256 `6c5e80a009cd28842726e9b209b5572079dfedf910139f1d6cdf37a70fb04589`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `c09ddf214ce47a31bdd8f9b54763c7d13de8f874a8c27a802069536d09b94eae`
* XNU SHA-256 `9a518d46ee9696473f16e0d85bb5b717c7652c6feffc13085c8c7fe91d3a761a`
* USB md0 SHA-256 `f3bd5a34728cf03e303c504ca94454d9f4061d9c0cd760aab3753962d72a8a1e`

## 2026-12-27 · Run 72 · GPU and neural processor temperatures

The iOS thermal service asked for two GPU averages, a GPU maximum and a pair of neural processor temperatures. The Pixel has [physical sensors for each zone](relay.md#polled-temperature-devices). The new kernel reads them in the same scan as the CPU probes. The GPU maximum requires both inputs. The startup stage, watchdog and thermal limits are unchanged.

The disk contains all 24 missing pages from run 71. It covers all 1,808 mapped pages of identityservicesd and all 867 of wifip2pd. We also filled the remaining code of CalendarLink, IMDaemonCore, DeviceActivity, ModelManagerServices and MapsSync. The [V4 packer](relay.md#packed-resident-blocks) found 1,401 partial groups where adding a total of 4,347 real pages reduced the space required by about 7.75 MiB. With all additions the disk grew by 2,342,912 bytes to 1,705,132,032 bytes. All 1,019,219 retained pages passed the independent comparison. The other 2,756,781 offsets returned errors.

The A76 fixture reached launchd with all 15 checks, zero missing reads, the 420-second reset and intact guards. The last comparison with the backing disk traces passed at 09:23:30.594 UTC. On slot A Android reported 100% and 33.4 °C. The RAM boot request completed at 09:23:49.419 UTC. The receiver acknowledged the transfer after 43.82 seconds.

On the Pixel, launchd appeared at four seconds. At 76 seconds the console showed SpringBoard PID 32, backboardd PID 65 and 80 processes. The first 146 seconds had zero failed reads. At 192 seconds there were 15 failed reads and eight watchdog check-ins. At 301 seconds the same two UI processes remained alongside 163 others.

The last sample at 305 seconds showed `HX 0FFF/0FFF/0FFF`. All 12 services registered, opened and returned readings. The watchdog reported `80001F8FC01FF7FE`, a drop from 39 to 31 missing names. The eight names that cleared were the expected `Tg2`, `Tg3` and `Ta0` entries. The maximum across the 28 on-chip inputs was 55.8 °C. The last of 151 battery readings was 33.1 °C at 4,180 mV.

The watchdog still ended the trial with `PANIC WD THERMAL` after 20 check-ins. The panel showed `TM 61/9/20`, `DM2 SU0 PB0` and zero presentations. Of the 158 failed reads, 25 were distinct. They decoded identically at all thresholds from 222 through 243. Android returned automatically on slot A at 09:33:02.842 UTC, 553.42 seconds after fastboot completed the RAM boot request.

* Android container SHA-256 `ea4f4998949987f4ff71cdc2de903bfb9b26fce552323462faba37ab2fcce172`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `aedd3883b88fd59f8fb7c5218efe91c6ab67c189394212632d5fd56a58b26a32`
* XNU SHA-256 `acab15920340eab47374eb0b8df57ef2b00b25a8d3de9a866e582d83d3b77906`
* USB md0 SHA-256 `06e67d18e4a552729631d62bbf0bd29aa00b945df2fa0d20095e37d8007a07bc`

## 2026-12-27 · Run 73 · Touchscreen and logging startup

The [A76 backboardd trace](relay.md#logging-preferences-at-startup) first sampled backboardd PID 65 at 326 seconds. From 491 through 1,291 seconds its only thread appeared in the same logging preference request in 41 consecutive samples. The watchdog client opened at 1,297 seconds. At 1,311 seconds backboardd had a second thread. By 1,351 seconds it was waiting on RunningBoard. Backboardd and thermalmonitord both exited with signal 9 in namespace 20. We did not see a frame in this interval. This guest had the three full APFS containers, with the run 70 data layout.

The new phone build records the first logging preference request and reply IDs for both UI processes and logd. It also connects the existing [FTM5 decoder to a digitizer service](touch.md#touch-during-ios-startup) on verified hardware. The event format passed 15,360 offline comparisons with the Mac HID framework. The timing report never stores a log message, and the contact counters retain no coordinates.

The earlier disk already had every page of logd, logd_helper and notifyd. Run 73 adds the 19 missing pages of diagnosticd and syslogd, all 25 distinct misses from run 72 and the rest of the affected regular files. It fills the remaining mapped code of CloudKit, MessageProtection, Transparency and AppIntentsIndex. The 1,706,459,136-byte disk passed 1,019,977 original-page comparisons. The other 2,756,023 offsets returned errors.

The phone image reached launchd on the Cortex-A76 fixture with all 15 checks and no missing pages. The live backing check passed at 09:38:43.367 UTC. Android had reported 100% at 32.2 °C on slot A. Fastboot completed the RAM boot request at 09:38:59.386 UTC and the receiver acknowledged the disk after 43.87 seconds.

The Pixel showed launchd at six seconds, then SpringBoard PID 32 and backboardd PID 65 at 76 seconds. The disk reported zero failed reads through 145 seconds. At 167 seconds the panel showed 126 processes, six watchdog check-ins and the first failed read at page 349384. That page starts the 27-page extent for ctkd. The first fuel gauge sample failed the range check. This build did not identify which measurement failed.

Android was back on slot A at 09:46:09.161 UTC, 429.77 seconds after the fastboot request completed. No final screen was captured. The cause of this earlier return, the touch status and the logging reply times are unknown. No interactive screen was observed.

* Android container SHA-256 `b4da3fc6e673c0b606ae27d912beda1135887f33e1fcb7140beaafcaa89a07c7`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `fbafb84795b152f93b58a8572da23475540d9cbce4e5827428532ab88aae1f89`
* XNU SHA-256 `0bd6668dee9bfc74ed76935b0c05bd948ba9424847d836d53ca02ea1b5ead105`
* USB md0 SHA-256 `f79b95fc633e6c894b984c76e8c221c84f040883b0a16a1e191d505ebfeb29ac`

## 2026-12-27 · Run 74 · More shared libraries in a smaller RAM disk

The [V5 reader](relay.md) stores each complete group of 16 pages in a checksummed Zstandard frame when it fits. Repacking the run 73 page set reduced the disk from 1,627.41 to 1,539.22 MiB. The four MiB stage and the set of populated offsets matched exactly. The new disk includes all 27 pages of ctkd, the rest of the mapped code, data and export ranges for shared libraries implicated by runs 68 through 73, related export groups and localization tables.

The 1,665,843,200-byte disk holds 1,055,751 source pages, up 35,774 from run 73. Both the host and the standalone kernel decoder matched the original bytes. The other 2,720,249 offsets failed reads. The 83 host tests passed, along with checks for malformed Zstd frames, the relay and the 15 startup files on the A76 guest. The guest reached launchd with zero misses.

The final check at 09:52:21.001 UTC covered 278,086 distinct backing reads, including the in-progress full-disk logd trace. Android reported 100% at 30.9 °C on slot A. The RAM boot request completed at 09:52:35.973 UTC. The receiver acknowledged the disk after 42.82 seconds. At 09:54:04 UTC the display already showed the checksum had passed and the loader was entering XNU.

The first battery reading was 30.5 °C at 4,280 mV. The new code uses the same integer charge conversion as the Pixel driver. We cannot identify which register caused the earlier range error in run 73. At six seconds the panel showed launchd, at 58 seconds the cache and at 72 seconds early boot, with no failed reads.

At 84 seconds the panel showed SpringBoard PID 31 and backboardd PID 65. At 138 seconds it still showed 79 processes, zero watchdog check-ins, no observed logging preference exchanges and `FT 2/6 H0`. The touchscreen probe stopped at its inherited pin check, before it could take control of the pins or register a digitizer. The gauge had published 67 readings. The highest on-chip temperature so far was 50.4 °C.

The first 184 seconds showed zero disk errors. At 194 seconds the panel showed two failed reads, at pages 1469176 and 1469177. Those are the compressed defaults.plist and factors.mdplist in the SpotlightResources defaults directory. At 200 seconds both UI processes were still present, with 138 processes in total and seven watchdog check-ins. No interactive screen appeared. The bootloader warning was visible by 09:58:13 UTC. Android was back at 09:58:34.206 UTC on slot A, 358.23 seconds after the RAM boot request completed. Android reported a watchdog reset. This label also occurred after other trials, and the last XNU screen was not captured. The service responsible remains unknown.

* Android container SHA-256 `47d7e2598b815259a8b12c1fa6fe186f9bc0f89245726dec8b7eb0e08fbe2d90`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `d2cf27588523fc82078a79dace948bfad537d92886a21b67aa8faf7ab318ce29`
* XNU SHA-256 `996dcf55af915be6bb3a092a5508abb8418e26fb8fe6ab291709ebdcb6fea190`
* USB md0 SHA-256 `5cd9b9ed6ba98b126f8b5fa1aab9a6065cf3348b20f86888126ddb466c9b76c4`

## 2026-12-27 · Run 75 · Mi 9 service directories and library coverage

[The Mi 9 comparison](relay.md#checking-the-mi-9-service-list) found 11 missing directories on the writable data volume. The new stage creates them in RAM for logd, the container managers and root's caches and logs. We verified the mode, owner and group in the compiled stage against all 15 supplemental entries. The four that already existed retained their restore metadata. This creates no accounts or setup preferences.

The selected disk includes all 22 job definitions, 23 distinct executable paths, 164 directly linked libraries and the required library chains for backboardd, runningboardd and logd. It adds 212 settings pages from the Spotlight resource bundle, including the two failed reads seen on run 74. All 1,076,710 source pages matched in the host and kernel readers. Across the two builds of this 1,700,036,608-byte candidate, only the 4 MiB stage changed. All 84 host tests passed.

The active kernel contains both logging probes. The console now records a [message ID mask](relay.md#logging-preferences-at-startup) and the [inherited pin state](touch.md#touch-pins-after-the-linux-relay). Early returns keep a completed diagnostic screen visible for 20 seconds. The independent 420-second deadline and the iOS watchdog remain active.

The Cortex-A76 guest reached launchd on the rebuilt stage after reporting the template, fresh version files and 15 of 15 file checks. The Pixel check at 10:05:09.767 UTC covered all 278,102 observed backing pages. Android had reported 97% at 30.5 °C on slot A. The RAM boot request completed at 10:05:26.647 UTC. The USB receiver acknowledged the disk after 43.80 seconds.

The receiver reported a 90-second loading checkpoint and then entered XNU. At six seconds the Pixel showed launchd and zero missing reads. The [pin survey](touch.md#touch-pins-after-the-linux-relay) read `11010111 10000000 C03C0` and `FT 2/6 H0`. All four SPI pads were in function 1 with their GPIO outputs off. The controls and clock vote matched the earlier direct test. Google [assigns these pads to QUP4](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/qcom/sm8150-pinctrl.dtsi#897) and [keeps that state in suspend](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/google/sm8150-floral-qup.dtsi#22). The XNU probe correctly stopped at its pin guard.

At 79 seconds the console showed early boot, SpringBoard PID 31, backboardd PID 65 and 79 processes. At 119 seconds the counts were unchanged. At 143 seconds it showed 99 processes, two watchdog beats and no failed reads. Both `LB` and `LS` read `138/138`. The first successful logging preference send and subsequent reply ID fell within the same second for each UI process. Logd also reported `LD 138/138`, with `LF` for all four message directions. The timing cannot measure time spent before a send succeeded, identify a particular client's reply at logd, or establish what was in the reply.

At 165 seconds there were 115 processes, four watchdog check-ins and no failed reads. The panel showed one failed read at 193 seconds and four at the last sample at 203 seconds. The pages map to a shared-cache link-edit record, GRDBv7Internal code and two parts of transparencyd. None of those observations identifies the job that triggered the reset.

The final screen showed `USERSPACE PANIC`, `TASK PID 1`, `LAUNCHD` and `SITE 3421426`. In the matching kernel the index resolves to the call to panic_with_options inside panic_kernel. It confirms a userspace request. The precise reason is unknown. One row of the exit summary overlapped the pin display and could not be read reliably. SpringBoard and backboardd retained their original PIDs. There were eight watchdog beats, zero presentations, `DM2 SU0 PB0` and all 12 temperature channels had returned data. The highest on-chip temperature was 53.1 °C. The 99th battery sample read 30.5 °C and 4,208 mV.

Android returned automatically on slot A at 10:12:58.418 UTC, 451.77 seconds after the RAM boot request completed. It reported 97% at 30.6 °C.

* Android container SHA-256 `d30145edecbf33cdeccf513d707bb066c9250955b138776c380575720c18e2cf`
* Linux Image SHA-256 `8f7d8ea655a3bca732ffdc29af9642336a2f806d2d4c223b58783bee1a06a2a4`
* ARM64 second stage SHA-256 `acdfb1f2b098828cbbdd9b6c275654c06a41ad2db3d365b25e8195809c1857ba`
* XNU SHA-256 `5333a79e7ba36aaaaa75a6eadb682d065bcf8ce96c8014cc7c06fe7ba1a97f56`
* USB md0 SHA-256 `e3aaa818158db5c352876a45b789204ebd91f06920b4d366571d93c108a98dac`

## 2026-12-27 · Run 76 · Leave the touchscreen bus to XNU

The [temporary relay](touch.md#touchscreen-ownership-during-the-relay) now skips Linux device registration for the Pixel's touchscreen bus. The rebuilt Linux configuration was identical to the previous one. The original flattened device tree still feeds the XNU loader, and the XNU pin and engine checks are unchanged.

This disk includes the four failed reads from run 75, the rest of transparencyd, GRDBv7Internal code and the other images sharing the missed export group. The A76 sample placed backboardd in CoreAccessories and later in a RunningBoard connection. The full-disk guest did not read accessoryd itself. The prior disk had every runningboardd executable page and 36 of 341 accessoryd pages. This build adds the other 305. The host and standalone reader both verified 1,078,329 pages on a 1,704,525,824-byte disk. The other 2,697,671 offsets returned errors.

All 85 host tests passed. Logging times now distinguish the [first send attempt](relay.md#logging-preferences-at-startup) from acceptance and reply. [The service report](relay.md#service-and-panic-fields) tracks eight more process names and keeps the pin and exit rows separate.

The short Cortex-A76 handoff test reached launchd with all 15 checks, no missed reads and the 420-second reset armed. It does not emulate this phone's QUP controller. The host also tested the Linux USB framing, disk checksum, load timer, kexec handoff and rejection of the wrong board. The final coverage check passed at 10:17:54.531 UTC with 278,102 distinct full-disk backing pages observed. Android had reported 97% at 31.0 °C on slot A. The RAM boot request completed at 10:18:09.830 UTC.

The phone displayed `SE4 RESERVED` at 10:18:20 UTC. The USB receiver acknowledged the disk after 43.84 seconds. The same console showed `BOARD CHECKED` and `SHA256 OK` before the 30-second loading checkpoint.

The Pixel displayed the 90-second loading checkpoint and `ENTERING XNU`. The startup console showed 15 of 15 checks at two seconds and launchd at four. It now reported `P 00000010 10000000 C03C0`, matching the [direct boot survey](touch.md#physical-readings--run-16). All eight pins were in GPIO mode with outputs disabled before the probe. The XNU touchscreen driver reached `FT 7/0 H1`. That requires the FTM5 identity check, both rail acknowledgements, the sensing command and a published digitizer. The initial sample alone cannot confirm an event reached iOS.

At 74 seconds the phone showed SpringBoard PID 31, backboardd PID 65 and 79 processes. At 169 seconds there were 117 processes and five check-ins with zero failed reads. Backboardd's first logging attempt, accepted send and reply all registered at 137 seconds. SpringBoard recorded all three at 138 seconds. There was no multi-second delay inside either of those calls.

At the same sample the touch field read `FT 7/0 H15`. An authorized client had opened the digitizer, obtained the event queue mapping descriptor and registered its notification port. The driver was still scanning. These cumulative flags do not identify the client or demonstrate a gesture in a visible app.

The first failed disk read appeared between 193 and 199 seconds. At 225 seconds the screen showed 157 processes, ten watchdog check-ins, nine failed reads and the same two UI process IDs. Six offsets transcribed from the live screen matched unbacked pages for a shared cache export group, SocialLayer, a CoreSpotlight schema, a Transparency model, a Health Bluetooth plug-in and a ScreenTime model index. This is a partial reading without a final grid checksum.

The phone was already at the bootloader warning on the next camera check. The final report was missed, so the reset cause, total missed reads and last presentation count are unknown. We saw no interactive UI. Android completed startup automatically at 10:27:05 UTC on the same slot with 96% battery at 31.6 °C.

* Android container SHA-256 `ce391945b494602ccc078aeecde858707222c25f725fe3100e0063eda7598369`
* Linux Image SHA-256 `b6d80fdee3e284153fc9f6df448753a30b2c9661cf7f50a951e13790e941635c`
* ARM64 second stage SHA-256 `d5e4b1a362743e8cdb878826d98befe86d851cb39d4abe8cac3f8466c9c7857e`
* XNU SHA-256 `4c7f6c62f5f4d0fbb14547a34f2a52ef810a853ef477f6b81d09e239fdbfd8b7`
* USB md0 SHA-256 `2b0f7cea670ef39d4026d28a56a34e146899a2612d7d1ae678464fc89912a5de`

## 2026-12-28 · Run 77 · Native XNU reads the Pixel partition table

The [Coral UFS driver](storage.md#native-xnu-reads--run-77) in [5766f9c](https://github.com/AlkalineDevelopment/hakios-coral/commit/5766f9c) read the physical Pixel 4 XL from XNU 12377.121.6. The phone used a temporary Android v2 boot container, an eight-core direct handoff and the 4 MiB open diagnostic root. No Linux relay, sparse system disk or emulator participated. The host verified the boot container against the original ARM64 Image and passed 86 tests, including controller fault cases.

The bootloader accepted the image at 00:50:17.216 UTC. At 00:50:39 the phone showed **UFS READ PASS**. The [photograph](gallery.md#native-xnu-reads-ufs--run-77) shows a 4096-byte logical block size, 15/15 matching GPT entries, identical data across three reads, 12 commands and 3/3 queue restorations. Each round independently read the two primary GPT blocks. The kernel checked both CRCs before returning bytes to PID 1.

All 28 temperature inputs were valid. The sample counter advanced from 6 through 8 to 12. The photo shows 352 tenths of a degree Celsius on the hottest probe. The sensor thread ran without the 420-second startup profile. PID 1 requests a restart after its observations, with an independent 90-second fallback for this short diagnostic. This run did not launch iOS or test its thermal watchdog.

At 00:51:39.125 UTC Android had completed startup on the same phone, build TP1A.221005.002.B2, slot A. The 68 by-name mappings matched the preflight inventory. Battery level was 100% and temperature was 26.0 °C. The elapsed time after fastboot accepted the image was 81.88 seconds. The driver issued no media writes. Checking names and lengths does not verify partition contents.

* Android container SHA-256 `ced4e2804e0900d0fc9747a4b7f9ca612587c6a2c8bc46fe59baa99a31ac7f56`
* ARM64 Image SHA-256 `4a39784178324dfe46ef9dfcc975435c06942db7357feea8efaddc42571f9b98`
* XNU SHA-256 `e72661e7d27184b9f6751e1023e2faa13a9ea0ce4345f7752eea500d1f1ac6f3`
* Diagnostic root SHA-256 `5def0b54e27112ae83e24d5344f7a238dce7cb31e2d328c99e13839c299af365`

## 2026-12-28 · Run 78 · Both GPT copies

The [updated UFS diagnostic](https://github.com/AlkalineDevelopment/hakios-coral/commit/dd29964) read both GPT headers and the declared entries from LUN 0. All three comparisons passed and the firmware queue was restored three times. The lab phone uses 4096-byte blocks. The backup array starts four blocks before the backup header. All 15 declared slots are occupied. The bytes after entry 15 are not uniformly zero. They do not form another declared slot.

The phone reported `userdata` at LBAs 2,482,176 through 31,209,466 inclusive, ending exactly at the last usable block. No partition was resized. Fastboot accepted the temporary boot at 00:57:25.228 UTC. Android returned on slot A after 79.94 seconds with the same 68 by-name mappings.

* Android container SHA-256 `d179f0b4070005434ebd07a39a2d81b83dffbd0404817a9262efcdf479bc1f90`
* ARM64 Image SHA-256 `708090796481eb3f87c004b2e0c64b275c0576ea2171f5460149665527082827`
* XNU SHA-256 `f8e3e5fc18a407ce7fc29f0b592eb3d6e1e0fcc5ff764dcfc2a9bd1bea1f7fd4`
* Diagnostic root SHA-256 `8aefc17f1485c2aee5c93ea0022a407bafb1c7ffe760c771b2dbce43e65be06c`

## 2026-12-28 · Run 79 · iOS volumes on UFS

Stock Android 13 staged the full 15,466,496,000-byte [iOS 27.2.1 disk](dsu.md) through the DSU installer. The source matched the private restore receipt. The transfer matched its SHA-256 on the phone. Android logged an invalid AVB footer on the APFS file and reported installation complete. DSU stayed disabled. Neither Android slot nor the partition layout was changed.

The [direct boot](https://github.com/AlkalineDevelopment/hakios-coral/commit/068b359) used eight CPUs, XNU 12377.121.6, a 4 MiB diagnostic stage and a 64 MiB fastboot container. The local suite passed 87 tests. Fastboot accepted the container at 01:15:31.175 UTC. The [phone photo](gallery.md#ios-volumes-on-ufs--run-79) shows UFS code 0, three geometry candidates, one selected extent, 173 verified reads of 64 KiB and 438 commands in total. The verified count includes cache fills and can include repeated groups.

The diagnostic switched root to System, mounted both Cryptexes and checked the read-only flags on all three APFS mounts. All 15 files matched their reference lengths and CRCs, covering 9,160,110 bytes. This was a sample. The driver validates each group on demand. The open PID 1 stopped at stage 7 with error 0 and requested restart after the 25-second display interval. No iOS service or UI was tested.

At 01:16:41.858 UTC, 70.68 seconds after fastboot accepted the container, Android had completed startup on the same phone, build TP1A.221005.002.B2, slot A. The same 68 by-name mappings were present and DSU reported installed and disabled.

* Android container SHA-256 `1a49111aca97af8a8d90277575d5457d14144f3b2d6792c846a37e921af093e5`
* ARM64 Image SHA-256 `731db1bf66dfcf393f4e970b86de50c3cc6745e7d2abe4b61bf592e4e3dc253f`
* XNU SHA-256 `c86788534d05a06469e4ce4e1a18fa1ff010d45f40f0c176f6387abbfa27b986`
* Diagnostic stage SHA-256 `f565f4d630775f848b8f9c95f1e33d2f14e6ce7c9ccf85b117dc567cb356e054`

## 2026-12-28 · Run 80 · First launchd from UFS

[The supervised startup profile](https://github.com/AlkalineDevelopment/hakios-coral/commit/460068b) kept the Android-managed image from run 79. The temporary 64 MiB package supplied an eight-core XNU kernel and the 4 MiB first stage. It retained the data template and created an empty writable RAM volume for iOS service data. No previous OS version was seeded. The loader requested no fixed reboot time. XNU kept the service watchdog, sensor thread and a reset on panic or return.

Fastboot accepted the image at 01:22:42.811 UTC. At 14 seconds the phone showed all 15 file checks, the Darwin Bootstrapper banner, three processes, 1,818 verified 64 KiB reads and UFS code 0. All 28 TSENS inputs were valid. The gauge stopped at pin configuration 7. Neither cache delivery nor early boot was seen.

The final display showed PANIC PROCESS EXIT, task PID 24, 2,622 verified groups, UFS code 0, zero presentations and zero watchdog beats. The last sample was at 50 seconds. Instruction index 5,286,834 in the matching kernel resolves to the call to panic_with_options in proc_prepareexit.cold.2 + 0x78. The report did not name the process. Android completed startup on slot A after 113.85 seconds with the same 68 mappings and DSU disabled.

* Android container SHA-256 `20076ba65ef03fcbef1e00d4656db7826343b91007b0a5870c6e56bc99189ef4`
* ARM64 Image SHA-256 `4b6d2e3fd6cbf74569083c0f59e932dfdb7c67a19b98d03da1e6f9b43877a8b5`
* XNU SHA-256 `2a81297d04c58cee28724299af2fd4ca5e081d69d60ae699f97fb51aa3619007`
* Startup stage SHA-256 `53e95fb915186371c9cacb6f7ca838ebfeef68d46096d892833a67b526d1ef70`

## 2026-12-28 · Run 81 · Verified job list and UI processes

[This kernel](https://github.com/AlkalineDevelopment/hakios-coral/commit/e10a42c) added the [single-entry job list verifier](dsu.md#job-list-verification) and preserved the bootloader's pull-up setting on the [battery bus](relay.md#pixel-battery-gauge). The first stage and Android-managed image were unchanged from run 80. The bootloader accepted the temporary image at 01:31:18.697 UTC.

At 52 seconds the live display showed JOBS CHECK PASS and cache delivery. At 70 seconds the phone showed early boot complete. The [104-second photo](gallery.md#springboard-and-backboardd-from-ufs--run-81) shows SpringBoard PID 31, backboardd PID 65, 79 processes, 7,334 verified groups and UFS code 0. All 28 SoC probes were valid. The hottest measurement was 45.7 °C with a peak of 47.3 °C. The battery gauge reported sample 52 at 28.7 °C and 4,365 mV.

The 231-second screen still showed the original process IDs, 119 processes, six watchdog check-ins, 33,413 verified groups and UFS code 0. The [first photographed startup bar](gallery.md#springboard-and-backboardd-from-ufs--run-81) replaced the console between 01:35:26 and 01:35:38 UTC. The blue band in the photo is a reflection. A startup bar does not establish that a user can interact with SpringBoard.

Two camera samples 102 seconds apart confirm motion. In the rotated images the bar spans about 228 pixels. At a grayscale threshold above 240, the bright leading segment grew from three columns to seven. The operator independently saw it advance. This comparison cannot predict a completion time.

The final report read **PANIC WD THERMAL** with a 369-second sample, 439 presentations, 20 watchdog heartbeats and the same two UI process IDs. UFS code was 0 after 46,164 verified groups. All 12 published temperature channels had been opened and read. The missing-input mask `80001F8FC01FF7FE` still named 31 sensors, matching run 72. The latest battery sample was 29.9 °C at 4,363 mV. The peak SoC reading was 51.5 °C. The report identifies an expired thermalmonitord check-in. It does not indicate a temperature trip. The data migrator appeared in the last sample. Setup and PreBoard were absent from all two-second samples.

Stock Android returned automatically at 01:38:37.121 UTC after 438.42 seconds, on slot A with the same 68 mappings. DSU remained installed and disabled. The 420-second timed profile was not used. This run did not reach a home screen.

* Android container SHA-256 `fb200a1aee02c6be669ffd00d15437b4e835811d870a0fcb913a6f5f3decba92`
* ARM64 Image SHA-256 `fe8f106673ecf181c48eebedabb7f40d51880cfadf82493c8e58573335c92ee7`
* XNU SHA-256 `7832746535226e3432d1716d2f46c271f72e99875581b7df137d650d5c1e00e6`
* Startup stage SHA-256 `53e95fb915186371c9cacb6f7ca838ebfeef68d46096d892833a67b526d1ef70`

## 2026-12-28 · Run 82 · Pixel thermal inputs and Setup preferences

[The combined build](https://github.com/AlkalineDevelopment/hakios-coral/commit/d8437d7) added a [Pixel temperature profile and independent guard](dsu.md#pixel-temperature-inputs), a normal non-cacheable UFS DMA window, read-only access to the staged applications, two [compatibility changes](comparison.md#changes-relevant-to-the-pixel) and the opt-in Setup preferences. Fastboot accepted it at 01:52:09.371 UTC.

At 133 seconds the phone showed `JOBS CHECK PASS`, `APPS 50 PREFS SET`, early boot complete, SpringBoard PID 31, backboardd PID 65, 79 processes, 16,940 verified reads and UFS code 0. The first stage read back all preferences. No gesture was sent. At 193 seconds the console showed a thermal service exit. The compositor took over seconds later. A bright segment grew from zero to five camera columns above 240 grayscale between two views 88 seconds apart.

The exit report showed **PANIC WD THERMAL**, `TM 61/6/2`, 20 watchdog beats, 228 swaps and the same two UI process IDs at 339 seconds. Both masks were full, `HX FFFF/FFFF/FFFF` and `HY 03FF/03FF/03FF`. All 26 temperature products had been opened and read. The peak die reading was 50.8 °C. Battery sample 170 was 29.1 °C at 4,365 mV. UFS code 0 accompanied 46,073 verified fills. DataMigrator was in the last sample, with no observed Setup or PreBoard process.

The first recorded thermalmonitord exit was SIGABRT in the signal namespace. This differs from the earlier watchdog kill. There was no missing-sensor list in the final report. Its absence cannot establish successful service check-ins. The profile had removed 11 sensor entries, changing the indices of other rows. The next trial retained all indices.

Android returned on slot A at 01:58:57.885 UTC after 408.51 seconds with unchanged mappings and DSU disabled.

* Android container SHA-256 `f86293eb9a6cd265bb86df200a2c022326d4a5f6f909295f889236da9913600e`
* ARM64 Image SHA-256 `96d5a8369c29154978736fd1bfbc4e223af91e0ec42a52f393deba149302a9c4`
* XNU SHA-256 `04134661f05d7c5d851398d1bb25a2872182979e6a3e30abba89286d525c2a6b`
* Startup stage SHA-256 `a6d678f4d09f4495bc0bf72067bf94015b22d8ae2a73da206506b6cb7674013f`

## 2026-12-28 · Run 83 · Supervised startup past ten minutes

Fastboot accepted the temporary image at 02:00:22.664 UTC. The [new first stage](https://github.com/AlkalineDevelopment/hakios-coral/commit/5f7aa37) kept the 62 sensor positions in their original order, preserving all 12 calculated entries and all 39 measured rows under supervision. Ten unmatched physical inputs became optional alongside the original optional Tarc. The kernel and the 14.4 GiB system image were identical to run 82. The [manual Home gesture property](touch.md#touch-during-ios-startup) was added after this build.

At 46 seconds the phone showed cache delivery, job verification and `APPS 50 PREFS SET`. At 96 seconds both UI processes were visible. At 186 seconds the phone reported 108 processes, 31,963 verified groups, UFS code 0 and four watchdog beats. The [photo](gallery.md#supervised-ufs-startup--run-83) shows `HY 03FF/03FF/0000` before the first completed read of that group. The battery gauge reported 30.4 °C and 4,365 mV at sample 93. The hottest of 28 on-chip probes was 50.4 °C.

The diagnostic still showed the original UI process IDs at 190 seconds and gave way to the startup bar by 02:03:53 UTC. In three photographs around 02:04:04, 02:06:56 and 02:10:35 UTC, the bright segment measured 3, 13 and 15 camera columns above 240 grayscale. The bar remained on screen more than ten minutes after the bootloader completed the transfer. That exceeds the two prior failure times and the historical 420-second timer. This observation alone cannot show the service's later check-ins, completed migration or a usable lock screen.

* Android container SHA-256 `1e40ad47c439163c1efd49e20c60e5e2fd02290848be719c74875248e19cf10e`
* ARM64 Image SHA-256 `4e31262080ecf1992d96e3662eea57b56611d9778f417960141ee1e113efafa2`
* XNU SHA-256 `04134661f05d7c5d851398d1bb25a2872182979e6a3e30abba89286d525c2a6b`
* Startup stage SHA-256 `14350065d6335938ed6af4fbbe4e842c2d183967efde3b2837fd799374107c4a`

A later photograph at about 02:26 UTC showed the bright segment near halfway. The operator ended run 83 manually while it was advancing. Android returned at 02:33:56.278 UTC on slot A with all 68 partition links unchanged.

## 2026-12-28 · Run 84 · First queued read

Fastboot accepted the temporary package at 02:38:00.825 UTC. After 300 successful single-slot commands the first queued read reported code 13. The stage stopped without mounting the system. Android returned automatically after 69.63 seconds. The [timer correction](https://github.com/AlkalineDevelopment/hakios-coral/commit/6060dce) below invalidates any inference about the actual duration of that request.

* Android container SHA-256 `7021b5250f983cd6e4a2dc8d7f078e55be50d481ecf9c6c3d253a36787bfbe70`
* ARM64 Image SHA-256 `95e2d2d5747ca1009fc4b05bbe008723f0e88f42af1aa3a37d30cc22358b07ac`
* XNU SHA-256 `ee92413b3fd96d015f1762d38752cdca6253bdf601279639ba7d1aad8ab14f87`
* Startup stage SHA-256 `0ead9e93cfaa921c6bbb67975934449a4c03258ab377cbf32ee7c7e5afcc041f`

## 2026-12-28 · Run 85 · Controller status and inherited clocks

At 02:44:44.585 UTC the trial separated the command buffers and used a polled request. The screen showed issued and pending masks of 2, controller status `10F`, events `401` and code 13 on command 301. Requested and measured MHz agreed at 1,632 / 710 / 826. Android returned automatically after 69.37 seconds with all 68 partition links unchanged. No slot was reused after a reported timeout.

* Android container SHA-256 `521f29cdca49cdce98de19194d5461ba9194cc2cb1ba2eafc6c585a28308339e`
* ARM64 Image SHA-256 `3027ae0a6278ea1b7e8f26989915cd4db9d375e0ce68f78627766c43e5c4619a`
* XNU SHA-256 `565e0efb4983231ee04b588b17983ec6fd9279393cfeeaa0100e6c580ac0be20`
* Startup stage SHA-256 `50897559f23ae899395c67166a244f0bc5f99e657401506e32c7d4443bf965a2`

## 2026-12-28 · Run 86 · One-slot control

At 02:46:17.622 UTC the same kernel and stage started without the queue sweep. The original single-slot path included the change to clear each touched DMA span once. The version marker read back as `VAR 24B156`. SpringBoard and backboardd were absent at 76 seconds and present at 98 seconds. The [102-second sample](gallery.md#faster-startup-on-ufs--runs-86-and-87) shows 79 processes and 10,575 verified groups. The two faster CPU domains stayed at their Android minimum rates.

At 404 seconds the phone still showed the diagnostic, 197 processes, 26 watchdog beats, DataMigrator present and no UFS error. The operator restarted the phone. Android returned at 02:54:35.423 UTC with the same 68 partition links. Its three CPU policies reported 18, 17 and 20 available frequencies, with no boost entries.

Discard the saturated `IO 9999.9`, wait and verification percentages from this build. Disassembly showed the Darwin assembler had treated the semicolon after `isb` as a comment, omitting the virtual counter read in the UFS driver. Code 13 in both earlier trials could be immediate. Console elapsed time, counts and CPU cycle sampling are independent.

* Android container SHA-256 `c634ee523656564f736ceb002613a2b056ef173ee8f383a2d7d20b0e85a86b0f`
* ARM64 Image SHA-256 `6168f749590b20bba1356208ba9d7aba57a79f88c5fea3981f53cdff714bcc05`
* XNU SHA-256 `565e0efb4983231ee04b588b17983ec6fd9279393cfeeaa0100e6c580ac0be20`
* Startup stage SHA-256 `50897559f23ae899395c67166a244f0bc5f99e657401506e32c7d4443bf965a2`

## 2026-12-28 · Run 87 · Queued reads and active clock control

Fastboot accepted the [combined build](https://github.com/AlkalineDevelopment/hakios-coral/commit/94d5075) at 02:56:35.052 UTC. The [linked timer check](../tools/ufs_timer.py) found 18 ordered counter reads. The phone passed both 31-group sweeps and selected depth 31. The same groups averaged 294, 187 and 146 µs per 64 KiB at depths 1, 4 and 31. This measures transfer cost within the sweep. It does not predict an end-to-end boot time.

Job verification passed by 32 seconds. The console showed the early boot message by 44 seconds and both UI processes by 52 seconds. The [56-second photograph](gallery.md#faster-startup-on-ufs--runs-86-and-87) shows 79 processes and 10,156 verified groups. At 151 seconds there were 133 processes, eight watchdog beats, 62,485 verified groups, no UFS error and a maximum live batch of 13. The controller reported 12 reductions, a peak die reading of 57.4 °C and 30.7 °C at the cell. Peak cycle rates for the three groups were 1,786 / 2,323 / 2,419 MHz. DataMigrator was present. These samples establish earlier service startup. Display and interaction must be measured separately.

* Android container SHA-256 `0807d77dfad89c0c8373996565f34c9c1ecf0e777d2d54d43776d52a82c32b1a`
* ARM64 Image SHA-256 `8190665e163d7484685f77f905ae525ebe1988198f83258d9bb2a419484ebe07`
* XNU SHA-256 `60bcaa9c703951b1da06071479626c3b8ab121dcd46219d430bb289e763e1fde`
* Startup stage SHA-256 `ca7a6d11a47481f3fbb79c2f61248332d048fe7abfd9e664ade3a4014836e1a3`

By 271 seconds DataMigrator had left the observed process list. At 440 seconds the console showed 202 processes, 37 watchdog beats, 78,834 verified groups and both original UI process IDs. The operator stopped this trial before a compositor handoff. Stock Android returned at 03:04:53.122 UTC on slot A with 68 partition links unchanged.

## 2026-12-28 · Run 88 · Thermal recovery and queue reuse

Fastboot accepted the temporary [temperature and queue revision](https://github.com/AlkalineDevelopment/hakios-coral/commit/cd9984c) at 03:07:11.977 UTC. The boot used the same 24B156 disk and fresh data settings as run 87. The driver checked the live OSM tables against the 55 ordinary states exposed by Android. The queue sweep again selected 31 slots. The averages at depths 1, 4 and 31 were 295, 188 and 146 µs per group. The [cache change](https://github.com/AlkalineDevelopment/hakios-coral/commit/aa9f325) also limits each waiting request to a single hint.

The console reported the job check by 24 seconds, then SpringBoard and backboardd by 36 seconds. At 42 seconds it showed 79 processes, 11,204 verified groups, zero UFS errors and peak cycle rates of 1,786 / 2,419 / 2,842 MHz. The hottest input was TSENS0 channel 8, [associated with CPU 5](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/qcom/sm8150-thermal.dtsi#1036). It peaked at 66.7 °C. The current maximum across sensors was 58.5 °C, the battery was at 31.5 °C and four thermal reductions had occurred. There were no reductions for missing inputs. All three requests were back at their stock maxima at 58 seconds.

At [159 seconds](gallery.md#active-thermal-control--run-88) the console showed 182 processes, 11 watchdog beats and 46,614 verified groups with no UFS error. The largest live batch was 11 groups. The hottest sensor was at 64.3 °C after a peak of 70.5 °C, with a cell reading of 31.8 °C. All 11 reductions were due to temperature. These samples do not test the 72 °C cap or force a restart. The host tests check the thresholds without heating the phone.

* Android container SHA-256 `48f0d06b8a175d78673eb6c2f0b6e1bb5238a0002c411b68be63f8a4385fab11`
* ARM64 Image SHA-256 `37b50869678832beaad24ea02387b1b0f4cc0b30f3b6e4160aef0b720febf161`
* XNU SHA-256 `27f575844937e6cda3c21757e480aa5d859bdde75e0c9eb2774f1f8bbb3e010c`
* Startup stage SHA-256 `4315dbfec2f225b8744f3d550f4c2753c8ef9ba916ea76f91b008dc8c3430bf0`

At 754 seconds the phone showed `TM 61 SIG 9 NS 20`. XNU namespace 20 means watchdog. The first recorded thermalmonitord process had been killed. There were 71 watchdog beats and 89,143 verified UFS groups. All 28 chip probes were valid, the hottest read 62.8 °C and the cell read 33.9 °C. The display latched the first exit, so this sample cannot tell us whether the job relaunched, which inputs it received or why it missed a check-in.

At 1,329 seconds both original UI PIDs were still present. The console showed 128 beats and 128,225 verified groups with UFS code 0. No iOS frame had replaced the console. The operator restarted the phone and Android returned at 03:30:20 UTC on slot A with the same 68 partition links.

## 2026-12-28 · Run 89 · Fresh UFS startup with clock control

The [performance-fresh build](https://github.com/AlkalineDevelopment/hakios-coral/commit/8d8f086) used the same 24B156 system image, eight cores, active OSM control, hardware guard, UFS queue test and Setup preferences as run 88. It omitted the `LastSystemVersion` files. The audit found no saved migration result. The new [service display](dsu.md#reading-the-live-log) adds two current PIDs, counts exits and tracks recent temperature copies.

The temporary boot was accepted at 03:31:50.507 UTC. The battery read 34.2 °C under Android. UFS selected depth 31 after measuring 298, 197 and 146 microseconds per 64 KiB group at depths 1, 4 and 31. At 100 seconds both UI processes were present. The requests were still at the inherited 1,632 / 710 / 826 MHz. The battery read 33.5 °C, above the 33 °C threshold for increases.

At 169 seconds the phone showed 103 processes, SpringBoard PID 31, backboardd PID 65, thermalmonitord PID 61 and DataMigrator PID 146. Neither monitored job had exited. The battery read 33.0 °C. Requests and measured peaks reached 1,786 / 1,805 / 1,920 MHz. UFS had verified 30,336 groups with code 0. There were three watchdog beats. The temperature interface had recorded no completed copy and no failed copy at this sample.

The bar replaced the console between 03:35:10 and 03:35:14 UTC, about 186 seconds on the startup clock. The version marker is a candidate explanation for the difference from run 88. Initial temperatures and the timing of the clock increases also differed. The console retires at the first frame, so the last displayed measurements cannot establish subsequent thermal service health.

The [two photographs](gallery.md#fresh-ufs-startup--run-89) show the last full diagnostic sample and the bar nearly 45 minutes after fastboot accepted the image. In the same camera crop, the bright part of the bar measured about 110 of 231 pixels at 03:57:39 UTC, 171 at 04:08:28 and 198 at 04:16:46. These measurements track the visible edge. They cannot determine how many migration tasks finished or predict the remaining time.

The bright part reached 214 pixels at 04:26:51 UTC, 219 at 04:31:55 and 223 at 04:37:21. Data Migrator in the local 24B156 restore can advance the display from elapsed time after it exceeds its work estimate. The steadily shrinking gap is consistent with that behavior. No lock screen or panic was visible before the operator restarted the phone.

Android reported a long-key reboot and completed startup by 04:39:07 UTC. The slot A check passed with 68 partition links and DSU installed and disabled.

At 169 seconds the disk lock had been held for 45.2 seconds, with 68% spent in digest checks and 16% waiting for transfers. The cache reservation, waiting range, Arm digest and clock counter changes came **after** this boot. No automated gestures were sent.

* Android container SHA-256 `a6f5c458a943da32f99e62d2f85a1b5969b4bd6ac86f95f877a21efc4979d11e`
* ARM64 Image SHA-256 `ebafb985e29383cbb09bc5e98db589075c9a2cbd3aa861eaf90d27ba6faa6308`
* XNU SHA-256 `51ffc4dff43dc735a7c29a7c8a4d17d5124733b7a71760f520d8a912d0d05acd`
* Startup stage SHA-256 `0a3af3c680fcd1626c639e1089abca2166e6b01973491d25ae12b24cfed95aa7`

## 2026-12-28 · Run 90 · Arm verification and platform UUID

Fastboot accepted the temporary [current-trace build](https://github.com/AlkalineDevelopment/hakios-coral/commit/8e4e3b0) at 04:39:31.580 UTC. The Pixel battery read 33.8 °C in Android. This trial kept all eight CPUs, the thermal policy, the read-only 24B156 storage and the 31-slot queue test. It seeded the current system version on fresh writable data and included the [platform UUID check](dsu.md#platform-uuid).

The early console showed `UUID OK` and `SHA ARM`. The first confirms a successful bounded kernel lookup. The second requires all eight CPU capability bits and agreement between both digest providers and the expected hashes for four groups. The queue selected depth 31 after measuring 299, 188 and 146 µs per 64 KiB at depths 1, 4 and 31. The job check passed by 52 seconds.

The [100-second photographs](gallery.md#ufs-verification--runs-89-and-90) each show 79 processes, both UI process IDs, UFS code 0, queue depth 31 and the same requested and peak clock rates of 1,632 / 710 / 826 MHz. Battery readings were 33.5 °C in run 89 and 33.9 °C in run 90.

| At 100 seconds | Run 89 | Run 90 |
| --- | ---: | ---: |
| Verified 64 KiB groups | 11,169 | 11,608 |
| Cumulative disk lock time | 18.0 s | 7.4 s |
| Verification share of lock time | 70% | 22% |
| Lock time per group | 1.61 ms | 0.64 ms |
| Estimated verification per group | 1.13 ms | 0.14 ms |
| Estimated hardware wait per group | 0.24 ms | 0.25 ms |

The per-group values divide the displayed cumulative times by the fill count. The verification and wait estimates also use rounded percentages. Verification cost fell by roughly a factor of eight while hardware wait per group stayed close. The cache policy, batching and startup preferences also changed. These two samples measure storage work during startup. They cannot establish how long it takes to reach a lock screen.

At 160 seconds the console showed 106 processes, three watchdog beats and DataMigrator PID 134. The maximum live batch reached 14. The driver had verified 29,849 groups without a UFS error. The disk lock time was 20.2 s with 22% in verification. The battery read 33.8 °C and all three requests remained at the inherited rates.

| Pixel 4 XL · 160 seconds | Same boot · 308 seconds |
| :---: | :---: |
| <img src="photos/ufs-dm-90.png" width="260" alt="Data Migrator PID 134, no exits, SpringBoard 31 and backboardd 65"> | <img src="photos/ufs-five-90.png" width="260" alt="Data Migrator PID 492 after three exits, last signal 9. All 26 temperature products were recently read."> |

At 308 seconds, `DM 492 X3 S9` identified three exits of [com.apple.datamigrator](../drivers/coral_boot_log.h) with SIGKILL as the most recent status. The [exit observer](../drivers/coral_startup.h) reports only the last status. It cannot identify the sender or say how the first two processes exited. The presence of an active process alone concealed the turnover.

The console still showed SpringBoard 31, backboardd 65 and thermalmonitord 61 with no recorded thermal service exit. All 26 temperature products had recent reads. There were 184 processes, 18 watchdog beats, 46,744 verified groups and no UFS error. Neither the startup bar nor an interactive frame had appeared at that point.

By 336 seconds the same row read `DM -- X7 S9`. No Data Migrator process was present at that instant. The count had increased by four in 28 console seconds and the most recent termination again reported signal 9. The watchdog counter had reached 21. This is why the change from ACTIVE to SEEN cannot be treated as successful migration.

* Android container SHA-256 `2cb9b455631431311d24acd92a7fc988f1e3445d43a37b33d8fe0da18f3012bc`
* ARM64 Image SHA-256 `57110fc4da61e2f5d67aef1481d9116d3dd13e888a67994a3b1e8c4ced80dd29`
* XNU SHA-256 `4142ba017a281ab1f0cecfbe9680b2c3726072ecc0402531abfb511f849e4c43`
* Startup stage SHA-256 `2c3bc7190eb25d1cde81c596617add99dd859eb190741f0a677e42315077b03b`

## 2026-12-28 · Run 91 · Mi 9 migration record

Fastboot accepted the temporary [mi9-trace build](https://github.com/AlkalineDevelopment/hakios-coral/commit/5444f0b) at 04:57:42.010 UTC. Android had reported slot A, 68 partition links, DSU installed and disabled, and a 31.0 °C battery. The build kept the full read-only 24B156 UFS image, eight CPUs, active thermal control, the 31-slot queue test and watchdogd. The [previous success record](dsu.md#applications-and-setup) exists only on a new RAM-backed data volume. This synthetic test input does not represent an observed migration result.

The console showed `A50 SEED UUID OK`. The queue measured 294, 187 and 145 µs per 64 KiB group at depths 1, 4 and 31. The job list passed by 22 seconds. The colder start allowed higher requests than in run 90, so elapsed times are not a controlled comparison of the two preferences.

At 40 seconds the Pixel showed SpringBoard PID 31, backboardd PID 65, 79 processes and 11,126 verified groups. Data Migrator had not yet been observed. Peak clock readings were 1,786 / 2,419 / 2,842 MHz. The hottest die reading was 63.9 °C after a 66.7 °C peak and the cell read 30.5 °C. UFS reported code zero and 5.5 seconds holding the disk lock with 12% spent in verification.

The [photographs](gallery.md#first-data-migrator-exit--run-91) show Data Migrator PID 123 at 101 seconds, then `DM123 S9 N1 UNK0` at 158 seconds. The committed exit reason belonged to Jetsam. XNU's `jetsam_do_kill` calls `exit_with_reason` directly, which is consistent with no matching signal request. This image did not display the Jetsam subcode.

At 251 seconds the current PID was 779 after five exits. The original SpringBoard and backboardd PIDs were still present with 201 processes, 21 watchdog beats, all 26 temperature products recently read and UFS code zero. The console remained visible. Android returned after a long-key restart at 05:03:02 UTC, 320.29 seconds after the temporary boot. Slot A, all 68 partition links and the disabled DSU state were verified.

* Android container SHA-256 `bf8053f35474d1fd70affd03a374e342f6c25d7226666fbe0d595b4b107f3c09`
* ARM64 Image SHA-256 `d9ff91662d7298f4a4c7561dfae0bcc506eaad7fb84e27abdbe70f6786b12310`
* XNU SHA-256 `efdf650451e83964ef51db1f31f2824862e31cc06782738778fb30ad2b12485c`
* Startup stage SHA-256 `c0709c6ee16b5bbf32f42c6bb727c55e543325204058346d09c1eb02f282faca`

## 2026-12-28 · Run 92 · Vnode capacity on the Pixel

Fastboot accepted the [temporary build](https://github.com/AlkalineDevelopment/hakios-coral/commit/6894df2) at 05:07:36.100 UTC. Android reported slot A, all 68 partition links, DSU installed and disabled, and 32.7 °C at the battery. The host verified 236,000 groups across the complete 15,466,496,000-byte 24B156 system image and checked the serialized device tree. This run kept the [Mi 9 migration record](#2026-12-28--run-91--mi-9-migration-record) and changed the [vnode target](dsu.md#vnode-capacity). The thermal guard and service watchdog remained enabled.

At 20 seconds the job check had passed, the console showed `A50 SEED UUID OK`, and the live count read `VN 1009/32768`. At 36 seconds it read `VN 1799/32768`. This confirms the running kernel used the larger target. The allocated count includes cached entries. It cannot establish whether run 91 exhausted reclaimable entries.

The 36-second sample showed 79 processes, SpringBoard PID 31, backboardd PID 65, thermalmonitord PID 61 and zero UFS errors. The queue selected depth 31 with 294, 188 and 146 µs per 64 KiB group at depths 1, 4 and 31. The CPU groups peaked at 1,786 / 2,419 / 2,842 MHz and all 28 temperature sensors returned readings.

At 99 seconds the Pixel showed 140 processes, six watchdog beats, `VN 4362/32768`, Data Migrator PID 124 with zero exits and all 26 temperature products recently delivered. UFS reported 37,599 verified groups with code zero.

| Pixel 4 XL | Run 91 | Run 92 |
| --- | ---: | ---: |
| Console seconds | 158 | 159 |
| Watchdog beats | 12 | 12 |
| CPU requests, MHz | 1210 / 1709 / 2131 | 1210 / 1709 / 2131 |
| Verified 64 KiB groups | 46,054 | 46,052 |
| UFS code | 0 | 0 |
| Processes | 195 | 205 |
| Data Migrator | Absent after one SIGKILL | PID 124, zero exits |
| Vnodes, allocated / target | Unmeasured | 7,823 / 32,768 |

At [21 watchdog beats](gallery.md#vnode-capacity--runs-91-and-92) both trials had the same three CPU requests and 26 recent temperature readings. Run 91 showed PID 779 after five Data Migrator exits at 251 seconds. Run 92 showed the original PID 124 with zero exits at 253 seconds. The vnode count was 10,968, with 229 processes, 51,565 verified groups and UFS code zero. Both photos still show the diagnostic console. Run 91 had no Jetsam subcode, so the reason for that run's first kill cannot be recovered from this comparison.

At 740 seconds the watchdog had stopped thermalmonitord PID 61 and the current PID was 583. The missing-sensor line began with `TG0B TH0A TH0F TH0X TH1A+`. The live HID counters also showed 26 recently delivered products. Those counters track copies and cannot show which readings the service accepted.

At 1,574 seconds the Pixel showed 32,768 allocated vnodes and Data Migrator PID 124 with zero exits. Thermalmonitord was on PID 849 after two exits. The 153 watchdog beats and UFS code zero showed continued kernel activity. At the last console check, about 51 minutes after fastboot, the original SpringBoard and backboardd PIDs were still visible. No bar or lock screen was observed.

Android returned about 56 minutes after the temporary boot. Both Android boot-reason fields reported `watchdog`. The camera did not catch the final reset, so its precise trigger is unknown. Slot A and the disabled DSU state were verified.

* Android container SHA-256 `beea4304752b4fbcccf6aa0d48f138270abc157c70ca86a76d7c384b25c11b3b`
* ARM64 Image SHA-256 `b65f95a346b50b7681e85cc1a7fd67736a320844e5f99fba1c440ba677a9cb88`
* XNU SHA-256 `6ded096be84da8166083dca240c998521368e82e68d9d81a193ad816a60bca31`
* Startup stage SHA-256 `8ade209543e67e02d7fafde84b72416864cf15bf70f31f6778b9f6e8dea7d475`

## 2026-12-28 · Run 93 · Fresh data with 32,768 vnodes

Fastboot accepted the temporary [performance-trace profile](https://github.com/AlkalineDevelopment/hakios-coral/blob/d0ca3aa1755c539fbc9d94b2ad5b0f7ba44abd4f/lab/phone-dsu.sh) at 12:45:51.774 UTC. The battery was at 100% and 24.9 °C in Android. Slot A, all 68 partition links and DSU installed and disabled were verified before leaving Android.

The XNU binary matched run 92 byte for byte. Both boots used the same read-only 24B156 UFS image, eight cores, active thermal control, queue sweep, platform UUID, 32,768 vnode target, Setup preferences and bar diagnostics. The new startup stage omitted both `LastSystemVersion` and `DMLastMigrationResults` from the fresh data volume. The host audit checked the embedded stage, all 236,000 UFS groups and the serialized device tree. No elapsed-time restart was scheduled.

At 46 seconds the Pixel displayed `A50 PREFS UUID OK`, 1,822 of 32,768 vnodes, all 15 file checks and the job-list check. SpringBoard PID 31 and backboardd PID 65 were present. The CPU groups reached 1,786 / 2,419 / 2,842 MHz. The UFS test measured 294, 194 and 146 µs per 64 KiB group at depths 1, 4 and 31. The controller selected depth 31 and reported code zero after 16,012 verified groups. The peak live batch was 11 groups.

[The bar photograph](gallery.md#live-migration-counters--run-93) at 12:47:41 UTC shows the 89-second console sample and presentation count 18. The bar was visible by this sample. Its exact first frame time is unknown. SpringBoard PID 31, backboardd PID 65, thermalmonitord PID 61 and Data Migrator PID 124 were present. One migration wrapper was active, with no recorded wrapper exits or failures. UFS reported 36,928 verified groups and code zero.

[Run 89](#2026-12-28--run-89--fresh-ufs-startup-with-clock-control) reached a similar bar near 186 seconds with the same Setup and migration preference choices. Run 93 started with a cooler battery and also had the later kernel optimizations. The timings cannot isolate the effect of any one change.

### The last two bar samples and return to Android

The Pixel returned to Android after about 91 minutes. No iOS lock or home screen was observed. The samples below come from the physical panel. The startup clock begins after fastboot, and the counters above the bar only refresh on a new presentation.

| Startup seconds | Watchdog beats | Presentations | Thermal PID | UFS groups | UFS lock time |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 89 | 5 | 18 | 61 | 36,928 | 21.3 s |
| 751 | 71 | 420 | 579 | 54,860 | 43.5 s |
| 1,325 | 128 | 751 | 579 | 55,256 | 43.7 s |
| 1,447 | 141 | 817 | 842 | 55,342 | 43.7 s |
| 2,143 | 210 | 1,225 | 1,105 | 56,346 | 44.3 s |
| 2,784 | 274 | 1,611 | 1,372 | 61,647 | 47.1 s |
| 3,016 | 298 | 2,744 | 1,372 | 69,117 | 64.7 s |
| 3,286 | 325 | 2,967 | 1,372 | 75,687 | 79.9 s |
| 3,610 | 357 | 3,175 | 1,372 | 76,488 | 80.5 s |
| 4,477 | 444 | 3,678 | 1,372 | 76,527 | 80.5 s |
| 5,051 | 501 | 3,679 | 1,372 | 77,249 | 81.0 s |

Through the 5,051-second sample the bar showed SpringBoard PID 31, backboardd PID 65, Data Migrator PID 124 with zero exits and one active migration wrapper. The thermal service changed PIDs four times. The first wrapper exit appeared by 3,016 seconds and the second by 5,051. Neither was counted as a failure. The counters do not identify individual plug-ins or their results.

[Two consecutive presentation counts](gallery.md#after-the-bar-stopped-moving--run-93) were 574 startup seconds apart. While the bar looked full, the watchdog advanced 57 beats and XNU verified another 722 groups. In 24B156, Data Migrator caps its time estimate at 99% and skips repeating an unchanged progress value. This explains how the display can stop updating during continued work.

The bar was still visible at 14:13:06 UTC. The panel was dark by 14:16:16. The camera preview caught the [return report](photos/ufs-return-93.png) at 14:17:05. The top rows of the report were outside the preview. The last process sample was at 5,434 seconds, with SpringBoard PID **2,875** and backboardd PID **65**. `DM2 SU0 PB0` means Data Migrator was present at the last sample and neither Setup nor PreBoard had been sampled. The report showed 3,689 presentations, 540 watchdog beats, 87,844 verified groups, UFS code zero and a battery reading of 32.3 °C.

`XNU RETURN` is a [fallback label](../drivers/coral_boot_log.h) when the bounded buffer lacks a recognized panic header. It identifies neither the return caller nor the reason SpringBoard restarted. The bootloader warning followed automatically. At 14:17:36 Android reported boot complete. Both `ro.boot.bootreason` and `sys.boot.reason` were `watchdog`, with no service named. The stock build, slot A, 68 numbered partition links and installed but disabled DSU were verified. No additional image was booted.

* Android container SHA-256 `bd97f987ddaeb800e165225ae4e49a163b573ac257204c459d3f2e8a9d33851d`
* ARM64 Image SHA-256 `e658802d946b651eafcb82c7c0d72f86ade20e9780b17b7c91244048c0583f47`
* XNU SHA-256 `6ded096be84da8166083dca240c998521368e82e68d9d81a193ad816a60bca31`
* Startup stage SHA-256 `28450006a85b830b57ca8c8388f81638499524ef0aec2e225876867cb5c89df5`

## 2026-12-28 · Run 94 · SpringBoard display component

Fastboot accepted one temporary [display-trace](dsu.md#display-completion-on-the-pixel) image from commit `ee8f44b` at 15:37:19.752 UTC. Before the test, Android reported slot A, 68 numbered partition links, DSU installed and disabled, 100% charge and 24.5 °C. The verified image retained run 93's fresh 24B156 data settings, Setup preferences, eight cores, active cooling policy, queue test, 32,768 vnode target and no elapsed-time reset. It added the return diagnostics from `91823c4` and a SpringBoard display component.

The host checked all 236,000 UFS groups and the local signature of the component extracted from the preboot volume. The 24B156 display interface matched the host test's 64-bit methods. The on-device results below distinguish successful registration from a completed transition.

At 26 console seconds the Pixel showed `A50 PREFS UUID OK`, all 15 file checks, a passed job check, 28 of 28 sensors and UFS code zero. The queue test measured 293, 189 and 145 µs per 64 KiB group at depths 1, 4 and 31. The startup bar was visible by 88 seconds.

The [230-second sample](photos/ufs-display-94.png) showed SpringBoard PID 31, backboardd PID 65 and Data Migrator PID 123. The display row `BL I1 X0 R0 D0` recorded one installation, no rejection and no display-mode request or completion yet. The phone reported 121 presentations, 19 watchdog beats, 51,387 verified groups and UFS code zero.

At [1,815 seconds](photos/ufs-thirty-94.png) those three PIDs and all four display counters were unchanged. The thermal service had changed from PID 61 to 580 and then 844. One migration wrapper was present with zero recorded exits. The watchdog had reached 177 beats and the compositor had presented 1,058 frames. The UFS counter reached 55,908 groups with code zero. Both photos are rotated crops of the physical panel that exclude the reflection below the progress bar.

* Android container SHA-256 `ce2b5948c691930a2c9dc4109df738679e6284cacabe662b867e8e983d61626c`
* ARM64 Image SHA-256 `33fb31e1086a3584be6b956f5b27c45123ac4d72181d13538724c06b0b333c44`
* XNU SHA-256 `2ffdda1f1b9f4aae9e32b0edb055251872aff8d1ecaf57f2c27846fac0409f7b`
* Startup stage SHA-256 `252dd1bd93ddeb6b47a5f2f53ff7f1fcf939018e03b8ac4ddfd14a6e9eb73082`

### SpringBoard watchdog panic on the Pixel

The [last bar photo and panic report](gallery.md#springboard-watchdog-panic--run-94) came from the same temporary boot. The bar appeared full at 4,479 seconds. By 5,076 seconds the Pixel had shown just one more frame, but the watchdog had counted 59 more beats and XNU had verified 858 more UFS groups.

| Sample (s) | Presentations | Watchdog beats | Verified 64 KiB groups | Wrapper exits | Failed exits | SpringBoard PID |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| [4,479](photos/ufs-plateau-94.png) | 3,821 | 444 | 76,571 | 1 | 0 | 31 |
| 5,076 | 3,822 | 503 | 77,429 | 2 | 0 | 31 |
| 5,454 | 3,832 | 542 | 88,412 | 5 | 1 | 2,887 |

The bar was still visible at 17:05:09 UTC. The panel was dark by 17:05:39. At 17:08:48 the [photo](photos/ufs-return-94.png) captured `PANIC WD SPRINGBOARD` and `WATCHDOGD` PID 56. The [watchdog report handler](../drivers/coral_watchdog.h#L181-L190) raised the panic at line 189 after watchdogd reported SpringBoard overdue. In the matching XNU binary above, `RET 2742025 P 5K/289K` maps to the call to `loader_return` in `_kdp_machine_reboot_type` with an active panic.

The first and latest recorded SpringBoard exits were `SB31 S9 N20` and `SB2837 S9 N20`. Both received SIGKILL in the watchdog namespace. The final sample showed a third SpringBoard PID and backboardd still at PID 65. The [display component](dsu.md#display-completion-on-the-pixel) recorded three installations, zero rejections, zero requests and zero completions (`BL I3 X0 R0 D0`). Neither exit identified a BacklightServices display-mode timeout.

Data Migrator had zero recorded exits. One of the five migration wrapper exits was marked failed. The trace does not identify the plug-in or establish why SpringBoard missed its check-in. UFS reported code zero. No lock or home screen was observed.

The phone restarted on its own. At 17:09:40 UTC Android reported boot complete on slot A with both boot reasons set to `watchdog`. The stock build, 68 numbered partition links and installed but disabled DSU were verified. No further image was booted.

## 2026-12-28 · Run 95 · Short UFS performance trace

At 22:01:23.495 UTC fastboot accepted the temporary [powerlog-trace](dsu.md#powerlog-comparison) image built from `a114d50`. The Pixel 4 XL started on stock Android slot A with the DSU installed and disabled, 100% charge and a 24.5 °C battery. The run used the same 24B156 disk as run 94, fresh RAM data, Setup preferences, no migration record, 32,768 vnodes, eight CPUs, the display component and the active thermal guard. The host verified the 236,000 group digests, stage, original job list and final image before the phone test.

By 26 console seconds all 15 file checks, early boot and the job check had passed. At 52 seconds SpringBoard PID 31 and backboardd PID 65 were present. The display showed 28 valid thermal channels, a 66.3 °C hottest reading so far, one thermal reduction and no invalid-input reductions. The three requested and peak frequencies were 1,786 / 2,419 / 2,842 MHz. The sweep measured 293 / 191 / 145 µs per group. The driver selected a limit of 31 and had seen a batch of 11.

| [Panel photographs](gallery.md#measuring-the-startup-wait--run-95) | 81 s | 161 s |
| --- | ---: | ---: |
| Presentations / watchdog beats | 28 / 4 | 110 / 12 |
| UFS verified groups including 66 during preparation | 35,321 | 47,650 |
| Actual unique / repeat fills after preparation | 27,974 / 7,281 | 35,562 / 12,022 |
| Consumed / issued waiter fills | 2,690 / 3,069 | 3,164 / 3,579 |
| Lock held / clearing DMA buffers | 19.1 / 0.4 s | 33.7 / 0.6 s |
| RAMFS file data / available memory | 207 / 4,332 MiB | 268 / 3,774 MiB |
| Read bytes requested | 1,467 MiB | 1,944 MiB |
| Demand lookups / direct 4 MiB model fills | 45,886 / 34,862 | 63,989 / 47,151 |

The startup bar was visible by 81 seconds. The exact first frame is unknown. At both samples, SpringBoard PID 31, backboardd PID 65, thermalmonitord PID 61 and Data Migrator PID 121 were present. The panel showed UFS code zero, no migrator or wrapper exits, `BL I1 X0 R0 D0` and `PPS1/0`. The PowerLog override passed readback. No execution attempt was seen. This does not establish which Mach services launchd registered.

At 161 seconds wrapper PID 162 showed 78 seconds of observation with 0.3 seconds of task CPU time. This includes neither any previous work nor CPU used by other processes. The storage lock p95/p99 acquisition buckets ended at 16.384/65.536 ms for hit-only reads and 1.024/32.768 ms for reads requiring the controller. A queued read can be satisfied while its caller waits. See the [counter definitions](dsu.md#measuring-cache-reuse-and-contention).

After the short test, the phone was restarted with the power button. Android reported `ro.boot.bootreason=reboot,longkey`. ADB confirmed boot complete at 22:05:40 UTC, 257 seconds after the fastboot acceptance, with the original slot A, 68 partition links, disabled installed DSU and 27.0 °C battery. No panic or interactive iOS screen was observed during the test. It did not test the late run 94 failure.

* Android container SHA-256 `17900c935304dfbd02da65404c5b558207b67e904b2e802525f21c0174aafa91`
* ARM64 Image SHA-256 `de5475a3b3b0507d84a5222e8ab5e5adfcd58091d1e013e088d37b2fc5396db4`
* XNU SHA-256 `a7deb60438875c3a3f40ed1aa5de385083a42f45bd526bab308e6f7ba3629670`
* Startup stage SHA-256 `5d3d59503a8ca6fe14bd40b3e469e5070999c51966d78839f1e7db80d90faccc`

## 2026-12-28 · Run 96 · Physical cache replay

Fastboot accepted the [diagnostic](dsu.md#standalone-performance-check) from `cbdbb14` at 22:24:52.204 UTC. Boot image SHA-256 was `79644ee34464fdf024c1e4d24e8cc8edb46ec4a260207576c62b5792b03a6ebb`. Every pass replayed 276,316 aligned 4 KiB requests from the same archived run 54 trace on physical UFS. Each pass referenced 21,342 distinct 64 KiB groups. The order is fixed and serialized. It cannot reproduce a live scheduler or service startup.

| [Physical result](photos/ufs-bench-96.png) | Time inside read calls | Verified fills | Ordered output |
| --- | ---: | ---: | --- |
| 4 MiB direct | 12.908 s | 25,107 | Match |
| 1 GiB eight-way | 10.844 s | 21,707 | Match |
| 1 GiB eight-way | 10.708 s | 21,707 | Match |
| 4 MiB direct | 12.338 s | 25,107 | Match |

Mean time fell from 12.623 to 10.776 seconds, down 14.63%. Fills fell 13.54%. Setup took 229 ms and available memory fell from 5,001 to 3,975 MiB. Counting setup once per pass would leave a 12.82% reduction. Across 46.798 seconds inside reads, controller polling accounted for 28.289 seconds, digest checks 3.986 seconds and DMA clearing 0.731 seconds. The separate queue sweep took 293, 187 and 147 µs per group at depths 1, 4 and 31. XNU selected 31. A single page-at-a-time replay does not exercise that depth.

Two writers and readback of their 32 MiB RAM file took 174,094 µs including process and syscall overhead. Summed mount acquisitions cost 3,350 µs and writer acquisitions 83,774 µs. These are deliberately conflicting writes on one file. They cannot establish wait time in migration.

The [skin thermistor](../drivers/coral_skin_adc.h) read 27.87 °C at raw code 13,476 and 29.62 °C at 12,888. All 36 samples succeeded. Android's last live reading before boot was 27.319 °C. Its first cached reading after the return was 30.023 °C. These readings are separated in time. No high-temperature trip was tested. Peak die was 48.8 °C, cell 26.0 °C at the last sample, maximum reported rates 1,786/2,419/2,842 MHz, zero cuts and zero invalid inputs.

The result was photographed at 22:26:26 UTC. Android reported boot complete at 22:27:13.415 UTC, 141.18 seconds after the temporary boot was accepted. Both boot reason properties read `watchdog`. The diagnostic had already posted PASS and requested a timed return. Stock build, slot A, all 68 partition links and installed but disabled DSU were checked again. No flashing or storage writes from XNU.

## 2026-12-28 · Run 97 · Charger readback and second cache comparison

The second [standalone diagnostic](photos/ufs-bench-97.png), from `88b7167`, started at 22:40:28.275 UTC. Image SHA-256 was `0eb10b6d7c291d20440a510a9eaf6f7ffe199b2c2cfbd93c57f1a67eaffc4f33`. It added the PM8150B charge-current reading and used the skin-based CPU ceilings. No Apple launchd ran.

Each of the four passes verified the ordered 276,316-page stream. The two 4 MiB passes took 12.887 and 12.490 seconds, the 1 GiB passes 10.851 and 10.712 seconds. Fills were again 25,107 and 21,707 respectively. Mean time inside reads fell 15.03%. The 230 ms allocation left 3,975 MiB available. The depth sweep measured 293/188/145 µs. The concurrent RAM test took 177,659 µs, including aggregate acquisition times of 3,259 µs for the mount and 85,278 µs for the writer lock.

Skin rose from 27.98 to 29.60 °C in 36 samples, following Android’s 27.399 °C live sample. The gauge read 26.0 °C at the end. Die peaked at 48.4 °C. The wired charger reported a 2,000 mA ceiling and state 4 (taper), error 0. No thermal cut or active current reduction was required. The phone returned to stock Android at 22:42:52.744 UTC after 144.42 seconds. Slot A, 68 partition links and installed but disabled DSU were unchanged.

## 2026-12-28 · Run 98 · LaunchServices on the Pixel

Fastboot accepted the temporary `native-trace` image from `88b7167` at 22:43:27.477 UTC. Image SHA-256 was `9adf0b1d26ad9e3e8ad233680cba2c19043991fae18542c9e8a2ae392d516079`. The 24B156 system was on UFS. Writable data was fresh, with the Setup preference and no previous build number or migration history. The service watchdog was active. No elapsed-time restart was scheduled.

| XNU elapsed | Physical observation |
| ---: | --- |
| 30 s | All 15 files checked, job verification passed, launchd and early boot observed. The vnode target was 32,768. |
| [46 s](photos/ufs-skin-98.png) | SpringBoard 31, backboardd 65, thermalmonitord 61. All 28 TSENS channels valid. Hottest 55.0 °C, peak 71.3 °C on A8, battery 27.0 °C, skin 31.81 °C. All three CPU groups reached their top recorded rates. UFS chose depth 31. |
| 62 s | The live view showed die 72.5 °C, battery 27.2 °C and skin 32.94 °C. The requested rates were still 1,786/2,419/2,842 MHz. |
| By 79 s | The startup bar was visible. Camera observation at 22:45:03 UTC was roughly 96 seconds after fastboot acceptance. The XNU display clock starts later. |
| 91 s | Data Migrator PID 119 and one wrapper. Bundle 01 was visible. |
| [99 s](photos/ufs-launchservices-98.png) | Six watchdog beats, 845 presentations, same UI and thermal PIDs, no observed migrator or wrapper exits. Wrapper 160 showed 16 elapsed seconds and 0.0 CPU seconds at display precision. Skin 34.58 °C, wired ceiling 2,000 mA, capacity 1,024 MiB. |

The [bundle observer](../drivers/coral_migration_watch.h) matched an open under `00LaunchServicesMigrator.migrator` by the wrapper's process identity. It cannot establish which method was executing. The first thread of SpringBoard showed a user lock. The other three sampled threads showed Mach receives. These [wait hints](https://github.com/apple-oss-distributions/xnu/blob/xnu-12377.121.6/osfmk/kern/block_hint.h) can occur during normal work. There was no evidence that this bundle failed.

The last frame showed 30,961 verified fills with UFS code 0, 17.4 seconds of storage lock occupancy, 41 ms of RAM mount lock acquisition and 4 ms of writer acquisition. RAM files used 218 MiB with 3,189 MiB available. The two demand models counted 37,215 and 30,790 fills. The physical total also includes work outside the models.

Android reported boot complete at 22:45:55.927 UTC, 148.42 seconds after acceptance. Uptime of 13.97 seconds puts Android kernel startup about 15 seconds after the last photo. The camera captured neither a terminal report nor an interactive iOS screen. Android reported `watchdog` on both successful timed returns too. No readable previous kernel log established the cause. Stock build TP1A.221005.002.B2, slot A, 68 partition links and installed but disabled DSU were unchanged.

The subsequent ADC recovery, charge-current rounding and display changes described in the [performance notes](boot-performance.md) were checked on the host only. They were absent from this image.

## 2026-12-28 · Run 99 · Early Android return

Fastboot accepted the temporary image at 23:09:27.014 UTC. The bar appeared by 100.4 seconds. The last camera sample at 140.5 seconds showed a peak of 79.9 °C on A9 and no UFS error. The screen went dark by 142.5 seconds. Android reported boot complete after 170.27 seconds. The image had a local 80 °C restart check. The camera did not capture a threshold crossing, a panic or the reset cause.

## 2026-12-28 · Run 100 · LMH on the Pixel

Fastboot accepted `4e31393` at 23:57:02.102 UTC. This [native trace](dsu.md#native-trace-on-the-bar) used the read-only 24B156 DSU backing, 1 GiB cache, depth 31, fresh RAM data, Setup preferences and no prior migration record. The service watchdog and sensor guard were active. There was no elapsed-time restart. Times below use fastboot acceptance as zero.

| Elapsed | Pixel observation |
| ---: | --- |
| [52.5 s](photos/ufs-lmh-100.png) | All 15 files, job check, platform UUID, 28 sensors and LMH ready. SpringBoard 33 and backboardd 65. The CPU requests reached 1,786 / 2,419 / 2,842 MHz. |
| 85.7–86.7 s | First transition from the diagnostic to the startup bar. |
| 158.2 s | A8 reached 80.2 °C and startup continued. |
| 211.6 s | The performance controller showed three interrupts. |
| [297.1 s](photos/ufs-lmh-irq-100.png) | 204 performance interrupts. Peak 84.9 °C on A8. The LaunchServices wrapper had 0.4 seconds of CPU time over 200 seconds. |
| 457.7 s | 367 performance interrupts, 42,625 verified groups and 29.5 seconds of UFS lock occupancy. RAM mount and writer waits totaled 180 and 42 ms. |
| [710.6 s](photos/ufs-migration-100.png) | The same wrapper, PID 152, showed 608 seconds and 0.4 CPU seconds. The last bundle was still LaunchServices. The first sampled wrapper thread showed a Mach receive. UFS rose to 42,791 groups and 29.6 seconds, with zero errors. The RAM counters reached 193 and 44 ms. |
| 754.1 s | Android completed startup after a manual restart. Slot A, 68 numbered partition links and installed, disabled DSU were unchanged. |

The screen still showed the startup bar at the last clear sample. No kernel panic or interactive screen was captured. The long wait coincided with negligible increases in both sets of lock counters. The sample cannot identify the server or prove that a particular call blocked. A follow-up adds [fast TSENS retries and minimum limit reporting](dsu.md#native-trace-on-the-bar). These were absent from run 100.

Temporary boot image SHA-256 `adc9240a05897ccceb947a9153374d0a264a48e04daaf69bc510ace22c456a66`.

## 2026-12-29 · Run 101 · Address check on fresh RAM data

The Pixel accepted the temporary 24B156 image at 00:12:22.122 UTC. The [kernel check](photos/ufs-mac-101.png) observed both local address properties, the WLAN service property and the board label before migration. The bar arrived by 85.7 seconds. At 700.5 seconds wrapper PID 149 had accumulated 0.3 CPU seconds in 609 seconds with LaunchServices the latest identified bundle. Run 100 showed 0.4 seconds at a comparable age. The address properties alone did not resolve the long wait.

At 770.8 seconds the same wrapper still showed 0.3 seconds of CPU time over 675 seconds. System reads had reached 43,598 verified groups with zero UFS errors and 28.7 seconds of storage lock occupancy. RAM mount and writer acquisition had taken 184 and 55 ms. Thermal service PID 62 had changed to 513. The camera did not establish why. Android completed startup after a manual restart at 816.2 seconds. No iOS UI or terminal panic was captured.

Temporary boot image SHA-256 `7628c819bddd9a8c17eb366e2c57f89f1cbc12a06bbd6373ed3c71f3170ff2dc`.

## 2026-12-29 · Run 102 · Writable APFS Data

The unlocked Pixel 4 XL on Android TP1A.221005.002.B2, slot A, reported the DSU installed and disabled. Fastboot accepted [449195c](https://github.com/AlkalineDevelopment/hakios-coral/tree/449195c) at 01:00:07.045 UTC. The temporary boot used the existing 24B156 System and Cryptexes, the 2 GiB DSU data allocation, 1 GiB read cache, depth 31, native temperature control and service watchdog. Elapsed-time restart was off. Setup preferences were present. There was no seeded migration result or previous OS version.

| Seconds after acceptance | Phone observation |
| ---: | --- |
| 24.3 | `DATA RW NEW` confirmed that PID 1 had synced, unmounted and remounted the APFS data volume and read back the template marker. System checks showed 15/15 files. |
| 53.4 | Launchd reported early boot. SpringBoard PID 31 and backboardd PID 66 were present. |
| [78.5](photos/ufs-data-102.png) | Data Migrator active. UFS code 0. The depth 1, 4 and 31 reference reads took 296, 191 and 149 µs per 64 KiB respectively. |
| 85.5 | First camera sample of the iOS startup bar. |
| 143.7 | Wrapper PID 149 had used 0.1 CPU seconds over 48 seconds. LaunchServices PID 126 used 100% of one core in the latest interval. APFS recorded 2,022 KiB written by that service. |
| 153.8–165.8 | Installer PID 228 appeared. Unique System app manifests opened by the two services rose from 0 to 137 to 264. |
| [219.0](photos/ufs-register-102.png) | The wrapper showed 0.3 CPU seconds over 123 seconds. LaunchServices used 171% of one core, with 119 percentage points on performance cores. The panel sampled a receive linked to container manager PID 77, less than a second old. It showed 264 unique app manifests, 7 extension manifests and 1,293 matching opens. No observed database creation or replacement yet. |
| 305.5 | The same wrapper still showed 0.3 CPU seconds. The extension count had reached 70. The driver reported 5,630 MiB written across the Data volume, with 82.2 seconds of queue ownership. |
| 335.6–391.8 | The extension count stayed at 110 as the total number of matching opens grew from 1,860 to 2,232. The panel again showed LaunchServices receiving from container manager. |
| 397.9 | The extension count moved to 111. LaunchServices used 162% of one core. The Data driver had transferred 12,591 MiB of writes and held the queue for 117.3 seconds across reads, writes and flushes. APFS recorded 6,209 KiB of writes by LaunchServices. These are different scopes. The driver total cannot be attributed to that one process. |
| 502.2 | At a wrapper age of 407 seconds, the wrapper showed 0.4 CPU seconds. LaunchServices used 164% of one core in the latest interval, including 163 percentage points on the performance cluster. |
| 695.0–[755.2](photos/ufs-thermal-wait-102.png) | Thermalmonitord PID 62 showed a special-reply receive linked to PID 62. The displayed age grew from zero to 60 seconds. The app extension count moved from 223 to 268 in the same period. |
| [761.2](photos/ufs-thermal-return-102.png) | Thermalmonitord PID 513 replaced PID 62. Run 101 on RAM had shown the same transition at 756.8 seconds. The panel did not record the exact request or the cause of the exit. |
| 765.2 | 264 app and 275 extension manifests, 4,232 matched opens. The 275 count matches the number of indexed PlugIns in the 214 built-in and 50 staged apps. The counter does not show which particular extensions were opened. |
| [1,030.1](photos/ufs-writes-102.png) | 80,937 MiB written on Data, 10,750 flushes and 439.3 seconds holding the Data queue. System held it for 28.3 seconds. The startup bar remained visible. Wrapper PID 149 was still in the LaunchServices phase. No lsd or installd exit, tracked save error or UFS error was visible. |

The owner manually restarted the phone. Android was up 1,075.8 seconds after acceptance. It reported `ro.boot.bootreason=reboot,longkey`, slot A, 68 partition links, DSU installed and disabled, and 35.2 °C battery temperature. No panic or interactive iOS screen was observed before that reset.

The Data counters measure cumulative transfers, including repeated writes. Free space cannot be derived from that total. The wrapper and server CPU fields use different units. No individual manifest open confirms registration.

Temporary boot image SHA-256 `fa7d861e18168f1108996aeed5a6da64911bae92cbcfaa3a2220a5f9e06b46df`.

## 2026-12-29 · Run 103 · Reopening Data

Fastboot accepted the temporary 24B156 image at 01:20:04.820 UTC. The Pixel used the same System and first-stage image as run 102. The kernel included the [outgoing page mapping correction](https://github.com/AlkalineDevelopment/hakios-coral/commit/9e8532d) and [write counters](https://github.com/AlkalineDevelopment/hakios-coral/commit/7187905). The `data-trace` profile excludes volume initialization. The service watchdog stayed active with no elapsed-time restart.

| Seconds after acceptance | Phone observation |
| ---: | --- |
| 23.8 | `DATA REOPEN` confirmed the volume owner check and readback of the existing marker after a manual reset. |
| 52.9 | SpringBoard PID 33 and backboardd PID 66 were present. |
| [72.1](photos/ufs-reopen-103.png) | Data Migrator active. System checks 15/15. Depth 1, 4 and 31 reference reads took 295, 192 and 151 µs per 64 KiB. |
| 73.0 | First observed iOS startup bar. Data had transferred 17 MiB of writes and held the controller for 0.6 seconds. |
| 104.2 | LaunchServices PID 122 had written 2,022 KiB. Data showed 35 MiB written, 434 flushes and 3.5 seconds of controller time. |
| [139.3](photos/ufs-apps-103.png) | The first observation of 264 different System app manifests opened. LaunchServices had written 6,173 KiB, as in [run 102](photos/ufs-apps-102.png). See the [comparison](boot-performance.md#apfs-writeback-on-the-phone). |
| 215.6 | With 19 extension manifests opened, LaunchServices used 193% of one core in the last interval. The migration wrapper had used 0.4 CPU seconds in 140 seconds. Data showed 138 MiB written, 1,526 flushes and 12.9 seconds of controller time. |
| [484.6](photos/ufs-wrapper-103.png) | Wrapper PID 170 had used 0.4 CPU seconds in 408 seconds. LaunchServices used 183% of one core in the most recent interval. There were 135 distinct extension opens and a single recorded slow LaunchServices reply (PID 77, 0.3 s). |
| 671.3–[731.5](photos/ufs-thermal-wait-103.png) | Thermalmonitord PID 62 again showed a receive linked to PID 62. Its displayed age rose from 0 to 60 seconds. Extension opens advanced from 245 to 275. |
| 711.5 | At 275 extension opens, elapsed time was 53.7 seconds shorter than on run 102. The driver had written 274 MiB. The [manifest inventory](boot-performance.md#reading-a-stationary-extension-count) leaves a gap in the framework scan. |
| [737.6](photos/ufs-thermal-return-103.png) | Thermalmonitord PID 463 appeared. SpringBoard, backboardd, Data Migrator, the wrapper and LaunchServices kept the same PIDs. |
| 902.2 | LaunchServices had written 19,671 KiB. Its latest sample showed 198% of one core. Data had transferred 296 MiB of writes and held the controller for 15.3 seconds. |
| [1,030.6](photos/ufs-writeback-103.png) | Data had written 309 MiB in total with 2,580 flushes, no reported error and 15.7 seconds of controller occupancy. The two UI processes and the LaunchServices wrapper retained their original PIDs. See [matched windows](boot-performance.md#sustained-writes-after-275-extension-opens). |
| [1,141.1](photos/ufs-ext-103.png) | The extension count reached 276. At least one tracked built-in ExtensionKit manifest had been opened. Between 275 and 276, 429.6 seconds elapsed, System controller time grew by 0.5 seconds and Data controller time by 1.1 seconds. LaunchServices used at least one CPU in 82 of 86 distinct readable samples. |
| 1,337.8–1,410.0 | PID 463 entered a thermal receive linked to itself about 600 seconds after its first appearance. The displayed wait age reached 66 seconds. The service reappeared as PID 662. The extension count went from 442 to 517 across the transition. |
| 1,484.3 | All 264 app and 601 extension manifests in the inventory had been opened. |
| 1,494.3 | First observed successful LaunchServices create and replacement of a name ending in `.csstore`. |
| [1,506.3](photos/ufs-ls-save-103.png) | Two creates and two replacements, zero tracked errors. Wrapper 170 had used 0.9 CPU seconds over 1,431 seconds. SpringBoard's selected wait was now a special reply linked to backboardd PID 66. |
| [1,518.4](photos/ufs-after-ls-103.png) | One wrapper exit with no observed failure. Wrapper 715 opened SystemAppMigrator. SpringBoard 33, backboardd 66 and Data Migrator 120 retained their PIDs. |
| 1,582.6 | Wrapper 715 recorded a 23.7-second receive linked to PID 719. Earlier samples identified the peer as `ASSETS719`. The wrapper's last recorded bundle was MobileSlideShow. |
| 1,815.5 | 26 database creates, 26 replacements, zero tracked errors. A SpringBoard thread showed a receive linked to backboardd for 307 seconds. |
| 2,016.2 | 52 creates and 52 replacements. Wrapper 715 had accumulated 125.8 CPU seconds in 502 seconds. See the [interval measurements](boot-performance.md#after-the-first-database-save). |
| 2,176.7 | 74 creates and 74 replacements. The selected wrapper thread showed syscall 515 with a wait age of 25 seconds. |
| 2,243.0–2,249.0 | The SpringBoard receive linked to backboardd reached 735 seconds. The next readable sample showed an unlinked Mach wait aged 741 seconds. A change in the peer label does not establish a reply. |
| [2,269.1](photos/ufs-install-wait-103.png) | Wrapper 715 showed a 117-second wait. Its CPU time held at 169.4 seconds. The retained minimum LMH ceiling on the performance cluster was 2,189 MHz. |
| 2,273.1–2,283.1 | The selected wait changed to a receive linked to `INSTAL726`. The database counters reached 75 creates and 75 replacements. Second wrapper exit, zero recorded failures. |
| [2,289.2](photos/ufs-sbmigrator-103.png) | Data Migrator 120 had a reply link to wrapper 1118. The wrapper opened the SpringBoard migrator. SpringBoard itself still had PID 33. |
| 2,305.2 | The same wrapper opened the MobileSafari migrator. The startup bar remained on screen. |
| 2,335.3–[2,618.3](photos/ufs-splash-wait-103.png) | The last tracked bundle was Passbook. The wrapper had repeated receives linked to SplashBoard PID 1127 and a selected semaphore wait aged 297 s. These can be different threads. |
| 2,644.4–[2,648.4](photos/ufs-worker-exit-103.png) | After a reply link to SpringBoard, wrapper 1118 exited with signal 9, namespace 2. The kernel matched the signal to Data Migrator PID 120. The next wrapper opened Preferences. |
| [2,668.5](photos/ufs-final-bar-103.png) | Final bar sample. Four wrapper exits, one failure, 75 database replacements. Data had written 3,418 MiB cumulatively. The screen was dark by 2,670.5 s. |
| [2,859.3](photos/ufs-panic-103.png) | SpringBoard watchdog panic. The XNU observer showed 2,833 s. SpringBoard PIDs 33 and 1330 exited at 2,713 and 2,774 observer seconds. PID 1367 and backboardd 66 appeared on the report. Five wrapper exits, one failure, no Data Migrator exit. |
| 2,905.1 | Android returned automatically on slot A. Both boot reasons reported watchdog. All 68 partition links matched and DSU remained installed and disabled. |

Temporary boot image SHA-256 `1272ae03a6a9286ef5f33ca90e307b43f0993d1a56e69cbb4b55d37f25178996`.

## 2026-12-29 · Run 104 · Repeat on the same Data

Fastboot accepted the same temporary package at 02:16:12.182 UTC. The kernel, stage, ARM64 image and Android container matched the run 103 hashes. Android still owned the same DSU allocation. No initialization or version seed ran.

| Seconds after acceptance | Physical Pixel 4 XL |
| ---: | --- |
| 23.3–60.6 | Existing Data marker read, 15 file checks passed, SpringBoard 31 and backboardd 66 started. Data Migrator became active. |
| [146.2](photos/ufs-first-exit-104.png) | First visible `SB 31 SIG 9 NS 20`. PID 254 appeared by 148.2 s. |
| 205.6–210.7 | SpringBoard disappeared again, followed by PID 294. Backboardd retained PID 66. |
| [268.1](photos/ufs-panic-104.png) | SpringBoard watchdog panic. The observer read 242 s. Two kills at 123 and 183 s, 23 watchdog beats, zero presentations, three display registrations, zero display requests. Data Migrator 122 remained present with no observed wrapper or wrapper exit. Thermalmonitord 62 had zero exits, UFS code zero. |
| 315.8 | Android boot complete on slot A. Both reasons reported watchdog. DSU installed and disabled, all 68 partition links unchanged. |

The [two returns](gallery.md#springboard-on-reused-data--runs-103-and-104) isolate an important distinction. The repeat reached the same watchdog failure without a visible startup bar or a recorded migration worker. This run cannot establish which individual files iOS reused. Neither run displayed an interactive iOS screen.

## 2026-12-29 · Run 105 · SpringBoard launch trace

Fastboot accepted [4eefff7](https://github.com/AlkalineDevelopment/hakios-coral/commit/4eefff7) at 02:34:08.738 UTC. The `data-trace` profile used the same 24B156 System and existing Data allocation. It kept the service watchdog, thermal controls, 1 GiB System cache and depth 31. The phone booted the temporary image once. The [trace key](dsu.md#launch-trace) describes the two asynchronous samplers.

| Seconds after acceptance | Physical Pixel 4 XL |
| ---: | --- |
| 25.7–48.9 | Data reopened. All 15 checks and the job check passed. SpringBoard 34, backboardd 66. |
| [64.0](photos/ufs-trace-open-105.png) | `V0200`, Data Migrator 120. LaunchServices 123 had one read-open before any observed create or replacement. No tracked manifests opened. |
| 77.1 | Three store read-opens, one early read-open, one removal and one replacement. |
| [120.4](photos/ufs-trace-folders-105.png) | SpringBoardHome resolving a localized icon folder name. The selected reply wait to PID 128 was on another thread. |
| 140.5–142.5 | The [saved sample](photos/ufs-trace-checkin-105.png) from observer second 120 matched the live one. Signal 9, namespace 20 on SpringBoard 34 at observer second 121. PID 254 appeared by 144.6 s. |
| [171.8](photos/ufs-trace-record-105.png) | A main-thread lock wait during the FrontBoard application list load. The last sampled wait age was below one second. |
| 185.9–208.1 | The main thread was running again. The watchdog killed 254 at observer second 181. PID 332 appeared. |
| 242.3–256.5 | CoverSheet settings, a MobileGestalt property read, then BaseBoard settings work. The SpringBoard-to-backboardd counter reached 135. |
| [265.5](photos/ufs-panic-105.png) | Watchdogd PID 57 reported expired SpringBoard at observer second 239, 23 beats. Three display handler registrations, zero requests and zero presentations. No recorded exits for Data Migrator, the plug-in wrapper or thermalmonitord. UFS code 0. |
| 273.6–[279.6](photos/ufs-trace-last-105.png) | The first exit page classified the supplied watchdog message as `SB NO CHECKINS`. The last page preserved UIKit and QuartzCore layout work, five store read-opens, two removals, two replacements, and zero app, extension and framework opens. |
| 313.8 | Android boot complete, slot A, all 68 partition links intact. Both boot reasons reported watchdog, DSU installed and disabled. Battery 31.6 °C. |

Temporary image SHA-256 `637c8cc2a93ac15e074144ebab59f413c6677d516b07941c84a5037d67dd5e7e`. The host rechecked the kernel, ARM64 image, Android container and stage hashes after the run.

## 2026-12-29 · Run 106 · First Setup controls

Fastboot accepted [56775a4](https://github.com/AlkalineDevelopment/hakios-coral/commit/56775a4) at 03:15:58.821 UTC. The `data-no-watchdog` profile mounted the existing 24B156 System and Data. It combined the [temporary service preference](dsu.md#temporary-watchdog-comparison), bounded exception logging and CPU measurements. Board sensor monitoring, clocks, LMH and charging supervision remained enabled. No demo swipe, migration seed, elapsed-time reset or slot change was requested.

| Seconds from acceptance | Pixel 4 XL observation |
| ---: | --- |
| 26.8 | `DATA REOPEN`, 15/15 OS file checks, `WD TRIAL`, depth 31 and LMH OK. |
| [58.0](photos/ufs-watch-trial-106.png) | SpringBoard 34, backboardd 65. Jobs passed. All 28 SoC sensor readings valid. |
| 63.0 | `V0200`, one early store open, zero replacements. Main thread 286 identified. |
| 161.7 | The same SpringBoard at observer second 141, beyond the previous first kills at 121 and 123. Three database replacements. |
| [208.1](photos/ufs-setup-process-106.png) | Observer second 186, beyond both prior second kills. Setup 314 used 175% of one CPU. The matching restore identifies `Setup.app` as `com.apple.purplebuddy`. |
| [219.2](photos/ufs-cpu-106.png) | Last diagnostic sample. SpringBoard 34, backboardd 65, observer second 198, zero presentations so far. 78 completed special replies, maximum 56 ms, no observed timeout or other receive error. |
| [220.2](photos/ufs-setup-controls-106.png) | Home indicator and circled information button in the next camera frame. The observer also reported a battery icon above the camera crop. The console retired. |
| 270.5–284.6 | Both bottom controls remained visible past the previous panics. No language selection or Home Screen was seen. |
| 286.6 | First dark frame. No panic report, bootloader screen or Android reconnection at the transition. A physical tap produced no visible response. |
| 437.0 | Android finished booting on slot A after a manual restart. `ro.boot.bootreason` reported `reboot,longkey`. DSU installed and disabled, 68 matching partition links, battery 31.9 °C. |

The last observed interval is [analyzed here](boot-performance.md#kernel-time-on-the-first-setup-screen). The direct image enabled the FTM5 path but omitted both arguments that start the separate key reader. Its display component completed mode requests and left the normal idle timer alone. Display sleep is plausible. The photographs cannot establish a sleep request, a working digitizer in iOS or a system hang.

Temporary image SHA-256 `81b54dff53a8bbf6adea02f1f56667bd157cf21e92cac354fa82b6f612d2ad1c`. All four artifact hashes matched after the run.

## 2026-12-29 · Run 107 · Two live input services

Fastboot accepted [7297ddc](https://github.com/AlkalineDevelopment/hakios-coral/commit/7297ddc) at 03:29:07.691 UTC. The 24B156 `data-no-watchdog` trial reopened the same DSU Data. The [loader](../loader/adt.c) started the FTM5 and PMIC pollers together. This profile also requested [five extra minutes](../user/display-idle.patch) on positive display idle timeouts.

| Seconds from acceptance | Pixel 4 XL observation |
| ---: | --- |
| 25.4 | Data reopened, launchd seen, 15 of 15 OS file checks and UFS code 0. |
| [48.5](photos/ufs-hid-published-107.png) | SpringBoard 31 and backboardd 65. `T-01 K-01 U7 P0` shows both devices published and all three keys available. |
| 56.6 | `T-07 K-07` confirms that readers opened both services and requested their queue descriptors. |
| [60.6](photos/ufs-hid-live-107.png) | `T+0F K+0F U7 P0` confirms a current reader and notification port for each service. No events had been enqueued at this sample. |
| 211.8 | Setup PID 342 led the CPU sample. The same SpringBoard 31 and backboardd 65 were still running. |
| 226.9 | Observer second 205. The trace recorded 83 completed special replies, zero timeouts, zero other receive errors and a maximum of 460 ms. |
| [228.9](photos/ufs-hid-last-107.png) | Final diagnostic screen. `T+0F K+0F U7 P0`, UFS code 0, LMH OK, 28 valid SoC readings. `SU1` means Setup had been seen earlier and was absent from this sample. It gives no exit reason. |
| [229.9](photos/ufs-hid-screen-107.png) | A Home indicator and circled information control appeared. The UFS overlay retired on presentation. |
| [292.2](photos/ufs-swipe-it-107.png) | The camera caught the Italian swipe instruction. A Korean prompt followed. |
| 350.4 | Both controls were still visible 120.5 seconds later. The prior run went dark after about 66 seconds. |
| 521.0 | The Home indicator, information button and prompt disappeared. The display was still dark at 525.0 seconds. |
| [527.0](photos/ufs-swipe-en-107.png) | The owner reported using the lock button to wake the display. The English prompt and both controls returned. No boot logo or Android reconnect intervened. |

The owner tried the upward gesture and tapped the information button. Neither changed the screen. The input row was no longer visible during the attempts. The wake response is evidence for the side button. This trial did not establish volume control or delivery of a finger contact to an iOS app.

Temporary image SHA-256 `affd338cde320fc2bde3969d2a766a833bb5e878bc77311471cf0d2451f701a7`. The four artifact hashes matched after the first frame. The owner restarted the Pixel. Android returned after 631.86 seconds with boot reason `reboot,longkey`, slot A, 68 partition links and DSU installed and disabled.

## 2026-12-29 · Run 108 · Touch queue on the Pixel

Fastboot accepted [c10a4f6](https://github.com/AlkalineDevelopment/hakios-coral/commit/c10a4f6) at 03:40:00.713 UTC. The [finger release and edge changes](touch.md#last-finger-release) were in the kernel. The stage hash matched run 107. The image reopened the same Data allocation.

| Seconds from acceptance | Pixel 4 XL observation |
| ---: | --- |
| 25.1 | Data reopened, launchd seen and 15 of 15 file checks. |
| 55.3 | SpringBoard 33 and backboardd 65. Both input devices published. |
| [62.3](photos/ufs-touch-open-108.png) | `T+0F K+0F U7 P0`. Both readers active. |
| 69.4 | First captured `T+1F`. At least one physical contact frame entered the touchscreen queue. |
| [74.4](photos/ufs-touch-sent-108.png) | The input row still showed `T+1F K+0F U7 P0`. No queue error recorded. |
| 246.7 | Setup 328 led the sample. SpringBoard 33 and backboardd 65 were still running. |
| 261.8 | The last launch trace showed 81 completed special replies, zero timeouts or other receive failures and a 75 ms maximum. |
| [263.8](photos/ufs-touch-last-108.png) | `SU2` and `T+1F K+0F U7 P0` on the last diagnostic screen. Setup was present at this observation. UFS code 0. |
| 264.8 | First white frame. |
| [275.9](photos/ufs-swipe-108.png) | First captured swipe prompt, information button and Home indicator. |
| 281.9–287.9 | White again, then the bottom controls returned. The camera caught a finger moving over the display. |
| 369.2 | Android completed startup on slot A after the owner restarted the phone. Boot reason `reboot,longkey`, all 68 partition links matched and DSU remained installed and disabled. |

The owner reported no visible response to taps or swipes. The input queue accepted at least one physical contact during startup. The console retired before the gesture attempts on the iOS screen, so the last confirmed step is the queue write. There is no evidence of a completed gesture, a language picker, the Home Screen or a panic. Testing stopped here.

Temporary image SHA-256 `61346f48ebd15f7333a21b5fe5c249ad5ee14194cc64276cefdc4c654167b700`.

## 2026-12-29 · Run 109 · Interactive SpringBoard

Fastboot accepted the temporary Metal image from [c27a281](https://github.com/AlkalineDevelopment/hakios-coral/commit/c27a2815416b5319bf31c1f34a9f40564006262d) at 12:41:52 UTC. The Pixel 4 XL started on Android slot A with its DSU installation disabled. The image used the [temporary watchdog comparison](dsu.md#temporary-watchdog-comparison) and reopened existing Data. No boot partition was flashed.

| Approximate seconds from acceptance | Physical Pixel 4 XL |
| ---: | --- |
| [34](photos/gpu-109.jpg) | `DATA REOPEN`, 15/15 files, SpringBoard PID 30, backboardd PID 65 and `WD TRIAL`. UFS reported `L1-2 G3B` and code 0. The GPU reported `GPU E5 COMMAND DB`. |
| 35 | Apple logo. |
| 50 | First Lock Screen clock. The [swipe prompt](photos/lock-109.jpg) was visible by 59 seconds. |
| 63–67 | The Home indicator followed a swipe from the bottom edge. The first page of apps appeared. |
| [70](photos/page-2-109.jpg) | The second page of app icons appeared after a horizontal swipe. |
| [111](photos/springboard-109.jpg) | The first page showed app icons and the Dock over the Stripe Yellow wallpaper. Both widgets still read “Waiting…”. |

The [GPU driver](gpu-port.md) stopped during power rail lookup or validation, before enabling Metal. The same image continued in software. No panic or restart appeared during observation. The separate No Metal image was not booted. This run demonstrates touch navigation on existing Data. It did not measure a fresh installation, normal watchdog supervision or app compatibility.

Temporary image SHA-256 `06e3307c815a63dfc4fa14b4485f8ed9e60a34aac319ccc4f3eaf2374ed8f621`.
