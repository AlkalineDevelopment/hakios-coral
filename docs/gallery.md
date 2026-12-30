# Coral boot photographs

The current target is **iOS 27.2.1 (24B156) on Pixel 4 XL**. Current entries document significant results on the physical phone, and the [last one](#a-day-of-making-it-smoother--runs-266-to-269) shows where it stands. Earlier paired entries show the Cortex-A76 guest on the left and the Pixel on the right. The [hardware log](hardware.md) records intermediate attempts, versions and checksums. Click an image for full resolution.

## 01 · Bootloader handoff

| QEMU · fixture | Pixel 4 XL · run 01 |
| :---: | :---: |
| <img src="images/marker.png" width="240" alt="Emulated display probe"> | <img src="photos/display-01.png" width="240" alt="Pixel showing FDT checked and RAM map clear"> |

The first [display test](display.md) drew inside the 36 MiB splash reservation and checked a 1 GiB window for XNU. The base address, pitch and map verdict agreed. Firmware reservations on a real phone can differ from the synthetic fixture.

## 02 · First XNU console

<img src="photos/console-02.png" width="660" alt="Pixel console showing PID 1, APFS, a child process and CORAL RAM TEST PASS">

The child exited successfully. The next sleep stalled, so this run needed a manual restart. Reproducing the stall in QEMU helped isolate the virtual timer interrupt. The [timer correction](direct.md) allowed the graphics test to run.

## 03 · XNU graphics and timed reset

| QEMU · Cortex-A76 | Pixel 4 XL · run 08 |
| :---: | :---: |
| <img src="images/xnu-qemu.png" width="240" alt="QEMU IOSurface result"> | <img src="photos/xnu-08.png" width="240" alt="Pixel photographed in Photo Booth showing XNU OK with a child exit of zero"> |

The open test program presented an IOSurface after XNU started PID 1 on an APFS RAM root. The stage number on the screen identifies the graphics test. Runs 03–05, 07 and 08 used the same image. This test has no iOS home screen.

## UFS controller · runs 06 and 09

| QEMU · UFSHCI 4.0 | Pixel 4 XL · run 09 · UFSHCI 3.0 |
| :---: | :---: |
| <img src="images/registers-qemu.png" width="240" alt="Emulated controller and a synthetic list address"> | <img src="photos/registers-09.png" width="240" alt="Pixel controller reporting idle with both doorbells clear"> |

The [register probe](storage.md) shows the differences between an emulated controller and the one Google firmware left running. Each display reports two stable samples and no pending commands. The list addresses are observations specific to these boots.

## Partition metadata · run 10

| QEMU · synthetic LUN 0 | Pixel 4 XL · run 10 |
| :---: | :---: |
| <img src="images/gpt-qemu.png" width="240" alt="QEMU with a four-block synthetic entry array"> | <img src="photos/gpt-10.png" width="240" alt="Pixel showing 15 of 15 GPT entries matched, CRCs passed and queue restored"> |

Both runs matched all 15 entries against the Android and fastboot inventory. The device needed four commands, including only two disk reads. QEMU issued an extra readiness check and read a longer entry array. The different capacities and command counts are expected. [Read the test design and limits](storage.md).

## Live board description · run 11

| QEMU · synthetic tree | Pixel 4 XL · run 11 |
| :---: | :---: |
| <img src="images/board-qemu.png" width="240" alt="Board mapping checks in QEMU"> | <img src="photos/board-11.png" width="240" alt="Live Coral device tree matching a 4096 MiB span and the CPU, key and touchscreen descriptions"> |

The [board probe](platform.md) calculated the contiguous span beginning at 4 GiB and identified the input devices from firmware descriptions. The scan times show the cost of parsing the tree on uncached hardware. The probe did not exercise the additional RAM, CPU cores or inputs.

## Faster board scan · run 12

| QEMU · indexed scan | Pixel 4 XL · run 12 |
| :---: | :---: |
| <img src="images/board-index-qemu.png" width="240" alt="QEMU measurement after indexing nodes"> | <img src="photos/board-12.png" width="240" alt="Same Pixel measurements after indexing, scan time 3452 ms"> |

The same board checks now save 17.2 seconds on this phone. Compare SCAN MS above and below the [indexing change](platform.md).

## Expanded XNU memory · run 13

| QEMU · audited Image | Pixel 4 XL · run 13 |
| :---: | :---: |
| <img src="images/xnu-13-qemu.png" width="240" alt="QEMU with 2815 MiB reported to PID 1"> | <img src="photos/xnu-13.png" width="240" alt="Pixel 4 XL with 2815 MiB reported to PID 1"> |

The loader now checks a 2816 MiB window on every boot. The kernel sees 2815 MiB after the panic reservation. The camera captured the new number on the same IOSurface test as run 08. [Hardware record](hardware.md).

## Camera notes

The first two photos are close-ups supplied by the phone owner. Later shots come from the Mac camera in Photo Booth, with the phone upside down in its dock. The saved camera files here needed a 180° rotation and a crop. The camera preview is mirrored separately. The lower edge of the screen extends just beyond the frame in run 08, and a narrow reflection crosses the PID line.

We used macOS sips for the crops and rotation, then Image I/O to omit personal metadata and check decoded pixel equality. No retouching, compositing or generative edits. Raw photographs and device logs stay outside the repository.

## PM8150 · run 14

| QEMU · three simulated presses | Pixel 4 XL · live polling |
| :---: | :---: |
| <img src="images/keys-qemu.png" width="240" alt="QEMU reporting three tested keys and six delivered events"> | <img src="photos/keys-14-late.png" width="240" alt="Pixel with three idle keys, 5348 reads, zero events and one second before reboot"> |

The camera caught the [earlier reading of 1,250](photos/keys-14.png) and the final second above. Each number on the right comes from a live XNU driver. [How the key test works](buttons.md) explains why emulated presses and a real idle phone have different results.

## Three button presses · run 15

| QEMU · synthetic inputs | Pixel 4 XL · physical inputs |
| :---: | :---: |
| <img src="images/keys-qemu.png" height="455" alt="The emulator records six simulated edges"> | <img src="photos/keys-15.png" height="455" alt="The real Pixel records six edges and shows Power, Volume Up and Volume Down as seen"> |

Each key was pressed and released once. Both runs used the same ARM64 Image and delivered exactly six records to PID 1. The phone photo has a tighter crop to limit reflected light from the laptop. No screen content was redrawn.

## Touch hardware survey · run 16

| QEMU · artificial values | Pixel 4 XL · after ABL |
| :---: | :---: |
| <img src="images/touch-map-qemu.png" width="240" alt="Virtual clock, GPIO and RPMh registers"> | <img src="photos/touch-map-16.png" width="240" alt="Pixel reporting live FTM5 clock and regulator data"> |

The [register guide](touch.md) decodes the differences. Both command database checks returned zero. This screen precedes sending any SPI commands to the touchscreen.

## SPI controller · run 17

| QEMU · simulated serial engine | Pixel 4 XL · camera details |
| :---: | :---: |
| <img src="images/se4-qemu.png" width="240" alt="XNU reports SE4 ready in QEMU"> | <img src="photos/se4-17-title.png" width="284" alt="GENI SPI, SE4 ready"><br><img src="photos/se4-17-info.png" width="284" alt="Stage 4, error 0, request 43C0"><br><img src="photos/se4-17-fw.png" width="284" alt="Clock branches 8200, source 1, firmware 100"><br><img src="photos/se4-17-fifos.png" width="284" alt="Status zero, TX 20102964, RX 20104900 and pin mask zero"> |

The right column shows four separate rectangular crops from one handheld photograph. The camera angle changes how wide each row is. These crops exclude the desk and preserve the pixels without perspective correction. See the [SE4 check](touch.md) for what the numbers measure.

## ST FTM5 identification · run 18

| QEMU · simulated ST controller | Pixel 4 XL · Photo Booth |
| :---: | :---: |
| <img src="images/ftm5-qemu.png" width="240" alt="Emulator returns 3639 with synthetic data 1234 after three packets"> | <img src="photos/ftm5-18.png" width="240" alt="Physical FTM5 reports chip ID 3639, data 0300, four transfers and zero errors"> |

On the right, the thin horizontal band is a screen reflection. The requested ID matches the emulator, but the remaining register bytes, transfer count and interrupt status differ. The phone answered the [SPI identity test](touch.md#chip-identity-in-xnu) before any scan request.

## First finger drawing · run 19

| QEMU · synthetic gesture | Pixel 4 XL · human gesture |
| :---: | :---: |
| <img src="images/swipe-qemu.png" height="484" alt="Synthetic tap and check mark in QEMU"> | <img src="photos/drawing-19.png" height="484" alt="Hand-drawn smiley on the real Pixel, 12 drags, 1039 moves and 12 releases"> |

The same ARM64 Image displayed both screens. QEMU supplied a tap and a check mark as ST wire packets. On the Pixel the operator drew a smiley with a finger. [The touch client](touch.md#finger-tracking-on-the-ram-root) rendered the latest 512 samples and kept cumulative counts. The photographed drawing shows 1,063 events. All twelve strokes met the drag threshold, so the display still requested a stationary tap.

A final tap changed the live display to **TOUCH PASS** with three seconds left. The shutter caught the subsequent restart. The saved photo above shows the earlier drawing. See the [run log](hardware.md#2026-12-26--run-19--live-contact-tracking) for both readings.

## CPU availability · run 20

| QEMU · eight virtual cores | Pixel 4 XL · firmware queries |
| :---: | :---: |
| <img src="images/soc-qemu.png" width="228" alt="QEMU CPU masks and synthetic transfer timings"> | <img src="photos/soc-20.png" width="218" alt="Pixel PSCI 1.1 reports CPUs one through seven off and no transfer errors"> |

The two machines agree on the boot CPU and seven offline cores. The [measured timings](platform.md#pixel-timings--run-20) differ. This probe only asked for core states.

## 2 active CPUs · run 21

| QEMU · Pixel timer and CPU map | Pixel 4 XL · camera |
| :---: | :---: |
| <img src="images/smp2-qemu.png" height="456" alt="Reference VM with 2 active cores"> | <img src="photos/smp2-21.png" height="456" alt="Pixel reporting 2 active cores, join mask 3 and child exit 0"> |

## 4 active CPUs · run 22

| QEMU · Pixel timer and CPU map | Pixel 4 XL · camera |
| :---: | :---: |
| <img src="images/smp4-qemu.png" height="456" alt="Reference VM with 4 active cores"> | <img src="photos/smp4-22.png" width="348" alt="Pixel reporting 4 active cores, join mask 15 and child exit 0"> |

The camera view is cropped to the counters to omit a reflection above the CPU count.

## 8 active CPUs · run 23

| QEMU · Pixel timer and CPU map | Pixel 4 XL · camera |
| :---: | :---: |
| <img src="images/smp8-qemu.png" height="456" alt="Reference VM with 8 active cores"> | <img src="photos/smp8-23.png" height="456" alt="Pixel reporting 8 active cores, join mask 255 and child exit 0"> |

The [CPU startup check](smp.md) ran on each core. XNU reported the same active count as the boot arguments requested, with no affinity errors.

## Upper four GiB · run 24

| QEMU · eight cores | Pixel 4 XL · camera |
| :---: | :---: |
| <img src="images/upper-qemu.png" height="440" alt="QEMU reporting 4095 MiB"> | <img src="photos/upper-24.png" height="440" alt="The Pixel running XNU with 4095 MiB, eight cores, mask 255 and child exit zero"> |

The memory count increased by 1,280 MiB over run 23. The difference between 4,096 and 4,095 MiB is the panic area.

## Both RAM banks · run 25

| QEMU · synthetic map | Pixel 4 XL · live FDT |
| :---: | :---: |
| <img src="images/banks-qemu.png" height="440" alt="Synthetic RAM map, 972 and 5120 MiB"> | <img src="photos/banks-25.png" height="440" alt="Photograph of the live RAM map showing 6092 MiB across two banks and 228 MiB of DMA requests"> |

The [bank checker](memory.md) found room for all eight dynamic requests in the lower bank. The display reports the high base as a physical address in MiB.

## Five GiB with eight CPUs · run 26

| QEMU · 5,119 MiB | Pixel 4 XL · camera |
| :---: | :---: |
| <img src="images/five-qemu.png" height="474" alt="Virtual Pixel map giving XNU 5119 MiB"> | <img src="photos/five-26.png" height="474" alt="Pixel showing 5119 MiB, eight active CPUs and SCHEDULER OK"> |

The kernel and APFS RAM disk now start in the [5 GiB upper bank](memory.md). The lower bank stays outside XNU's general-purpose allocator.

## Display timing · run 27

| QEMU · synthetic 90 Hz | Pixel 4 XL · inherited 60 Hz |
| :---: | :---: |
| <img src="images/te-qemu.png" height="450" alt="QEMU generated 90 Hz pulses"> | <img src="photos/te-27.png" height="450" alt="The Pixel panel produced 48 stable periods at 60 Hz, median 16686 microseconds"> |

The [measurement](display.md#read-only-te-measurement) distinguishes two pulse rates. The two columns intentionally show different inputs. The phone used the bootloader's existing mode.

## Eight threads working across 2 GiB · run 28

| QEMU · workload | Pixel 4 XL · camera |
| :---: | :---: |
| <img src="images/load-qemu.png" height="452" alt="QEMU verified 131072 pages"> | <img src="photos/load-28.png" height="452" alt="Real phone shows eight workers, CPU mask 255 and zero bad pages"> |

The upper [mask](smp.md#worker-dispatch) counts the logical CPUs sampled in user mode. The lower mask records CPUs starting under XNU. Both read 255.

## Starting on the performance core · run 29

| QEMU · transferred startup | Pixel 4 XL · camera |
| :---: | :---: |
| <img src="images/prime-qemu.png" height="470" alt="QEMU booted on core 7 and verified 2 GiB"> | <img src="photos/prime-29.png" height="470" alt="Pixel reporting BOOT CORE 7, all eight active, both masks 255 and zero bad pages"> |

The [direct handoff](smp.md#performance-first-boot) left all eight CPUs available to applications with the default Edge scheduler. The processor on which firmware started rejoined under XNU.

## iOS 27.2 volume reads · run 30

| QEMU · Coral firmware fixture | Pixel 4 XL · camera |
| :---: | :---: |
| <img src="images/system-24B119-qemu.png" height="470" alt="QEMU checking three mounts and fifteen original iOS files"> | <img src="photos/system-30.png" height="470" alt="Pixel display showing APFS READ PASS for 24B119, 15 matches, core 7 and two zero PAC masks"> |

The [open first process](../user/volumes.c) read the full contents of 15 files after changing the root mount. The camera photo shows the same results as the emulator, including both zero CPU feature masks. A faint horizontal reflection crosses the error line.

## iOS 27.2.1 volume reads · run 31

| QEMU · Coral firmware fixture | Pixel 4 XL · camera |
| :---: | :---: |
| <img src="images/system-24B156-qemu.png" height="470" alt="QEMU showing APFS READ PASS for iOS 27.2.1 build 24B156"> | <img src="photos/system-31.png" height="470" alt="Pixel 4 XL showing three read-only mounts, 15 matches and zero errors on 24B156"> |

The [same test](userspace.md) read 9,160,110 bytes from the 27.2.1 release. All 15 file sizes and CRC32 values matched the Mac copies. Stock Android returned automatically after 90 seconds.

## Kernel profile on hardware · run 34

| Local image check | Pixel 4 XL · Photo Booth |
| :---: | :---: |
| <img src="images/system-profile-qemu.png" height="450" alt="Emulated APFS and kernel profile checks"> | <img src="photos/profile-34.png" height="450" alt="The Pixel reports kernel mask 63, 15 matches, stage 7, error 0 and boot core 7"> |

[Run 34](hardware.md#2026-12-27--run-34--visual-check-of-the-kernel-profile) reused the 45-second image from run 33. The camera original was rotated 180 degrees and cropped to the screen with macOS sips. The faint reversed lettering is a reflection of the Photo Booth preview. All 15 file checks passed. No Apple executable was started by this test.

## Updated RAM boot profile · run 35

| QEMU · Coral firmware fixture | Pixel 4 XL · Photo Booth |
| :---: | :---: |
| <img src="images/system-profile-qemu.png" height="450" alt="QEMU verified 15 file reads, kernel mask 63 and zero errors"> | <img src="photos/profile-35.png" height="450" alt="Physical Pixel reports APFS READ PASS, 15 matches, boot core 7 and CPU mask 255"> |

[Run 35](hardware.md#2026-12-27--run-35--updated-ram-boot-profile) used the rebuilt image. Its QEMU capture was byte-for-byte identical to the one above. The phone photo was rotated 180 degrees and cropped. The first process still stopped after the file checks.

## Running Apple’s vm_stat · run 36

| QEMU · audited phone image | Pixel 4 XL · Photo Booth |
| :---: | :---: |
| <img src="images/vmstat-qemu.png" height="450" alt="XNU ran the arm64e vm_stat child and received a 16 KiB page report"> | <img src="photos/vmstat-36.png" height="450" alt="Pixel shows child PID 2, wait status 0, page size 16384 and three VM fields"> |

For the first time in this series, the Pixel [ran an Apple program](hardware.md#2026-12-27--run-36--apple-vm_stat-on-the-pixel). The open first process launched the original iOS 27.2.1 `/usr/bin/vm_stat`, read its output and waited for it to exit. The number 3 counts the free, active and wired field labels. The camera image is rotated 180 degrees and cropped.

## RAM disk above the bootloader limit · run 48

| Cortex-A76 QEMU · 347 MiB disk | Pixel 4 XL · same disk |
| :---: | :---: |
| <img src="images/vmstat-qemu.png" height="450" alt="A76 simulation of the resident disk reporting 16 matches and vm_stat exit status 0"> | <img src="photos/resident-48.png" height="450" alt="Pixel showing the same 16 matches and vm_stat exit status 0 after receiving 347 MiB over USB"> |

[Run 48](hardware.md#2026-12-27--run-48--347-mib-in-ram) transferred a 347 MiB iOS 27.2.1 disk after Linux started. That exceeds the 256 MiB maximum reported by the Pixel bootloader. Both tests ran Apple's `vm_stat` and saw 16 KiB pages. The QEMU capture for this disk matched the run 36 frame byte for byte. The Pixel photo is from run 48. The earlier [handoff](hardware.md#2026-12-27--run-46--linux-to-xnu-in-ram) and [USB test](hardware.md#2026-12-27--run-47--second-stage-over-usb) are in the hardware log.

## Apple launchd completes early boot · run 50

| QEMU · eight Cortex-A76 CPUs | Pixel 4 XL · run 50 |
| :---: | :---: |
| <img src="images/early-boot-qemu.png" height="450" alt="A76 guest showing 15 of 15 files, launchd early boot complete, backboardd PID 65 and four missing reads"> | <img src="photos/early-boot-50.png" height="450" alt="Pixel showing 15 of 15 files, launchd early boot complete, backboardd PID 65 and nine missing reads"> |

Both runs reached the end of early boot in iOS 27.2.1. Apple's launchd received its cache and backboardd was running as PID 65. The [XNU startup console](relay.md#reading-the-startup-console) reports those observations. SpringBoard appeared briefly on the [phone](hardware.md#2026-12-27--run-50--apple-launchd-on-the-pixel) before the photo. Its PID is absent in both frames. We did not see a home screen.

The Pixel photo shows 82 seconds. The A76 guest used the wider [run 51 disk](hardware.md#2026-12-27--run-51--wider-apfs-coverage) and a longer VM timer. Its frame shows 369 seconds. The missing reads occurred at different blocks. The original phone image was rotated 180° and cropped, with no screen content changed.

## iOS startup bar · run 59

| QEMU · eight Cortex-A76 CPUs | Pixel 4 XL · run 59 |
| :---: | :---: |
| <img src="images/startup-bar-qemu.png" height="450" alt="First backboardd frame in the A76 guest with a narrow gray startup bar on black"> | <img src="photos/startup-bar-59.png" height="450" alt="Photo of the Pixel 4 XL showing the startup bar after the XNU console disappeared"> |

The Pixel displayed its first iOS 27.2.1 (24B156) startup frame in [run 59](hardware.md#2026-12-27--run-59--covering-the-later-a76-reads). The bar appeared about 138 seconds into startup and stayed visible for at least 39 seconds. The last console sample showed SpringBoard PID 32, backboardd PID 65 and zero failed reads. The phone returned to Android automatically. We have yet to see a home screen.

The images show the same milestone on different builds. The A76 guest used the [run 54 RAM disk](hardware.md#2026-12-27--run-54--lz4-hc-and-panic-location) and a longer timer. Its first 1440 × 3040 BGRA swap came from backboardd after 2,238 seconds of emulation. The phone used the expanded disk and a software watchdog. We rotated the Photo Booth image 180° and cropped it to the display. The bright strip below the bar is a reflection of the Mac.

## Native XNU reads UFS · run 77

<img src="photos/ufs-xnu-77.png" width="320" alt="Pixel 4 XL displaying UFS READ PASS with 15 matching partitions, three identical reads, three queue restorations and 28 live temperature inputs">

[Run 77](hardware.md#2026-12-28--run-77--native-xnu-reads-the-pixel-partition-table) moved the [partition table read](storage.md#native-xnu-reads--run-77) into XNU. The phone read the same 8192 bytes three times and restored the firmware queue after each read. The hottest sensor measured 35.2 °C at sample 8. An open diagnostic drew this screen. The horizontal strip is a reflection. We rotated the camera image 180° and cropped it to the phone.

## iOS volumes on UFS · run 79

<img src="photos/dsu-79.png" width="320" alt="Pixel 4 XL displaying APFS READ PASS for iOS 27.2.1, three read-only mounts, 15 matching files and zero errors">

[Run 79](hardware.md#2026-12-28--run-79--ios-volumes-on-ufs) is the first time XNU read all three iOS volumes from this Pixel's internal storage. The [Android-managed disk](dsu.md) occupied a single extent. XNU checked 173 groups of 64 KiB during the test. Our diagnostic drew this screen before Apple launchd. The horizontal strip is a reflection. We rotated the photo 180° and cropped it to the phone.

## SpringBoard and backboardd from UFS · run 81

| Verified early boot · 104 seconds | First iOS startup bar · same Pixel boot |
| :---: | :---: |
| <img src="photos/ufs-launchd-81.png" width="280" alt="Pixel 4 XL at 104 seconds with job list verified, early boot complete, SpringBoard PID 31, backboardd PID 65, UFS code 0 and live battery readings"> | <img src="photos/ufs-bar-81.png" width="280" alt="Pixel 4 XL startup bar on black after the iOS compositor took the screen from the diagnostic"> |

[Run 81](hardware.md#2026-12-28--run-81--verified-job-list-and-ui-processes) reached Apple's early boot completion message using the [full UFS system image](dsu.md). The original startup job list passed the [on-device checks](dsu.md#job-list-verification). At 104 seconds the diagnostic counted 79 processes, 7,334 verified 64 KiB reads, 28 SoC temperature inputs and 52 battery samples. The diagnostic on the left yielded the screen to the iOS compositor about four minutes into startup. Both photos show the same run, rotated 180° and cropped to the phone. The blue strip below the bar is a reflection of the Mac.

The operator observed slow movement. Two photos show the bright edge advancing by about four camera pixels over 102 seconds. The last report counted 439 presentations before the thermal service watchdog ended the run. Android returned to slot A automatically.

## Supervised UFS startup · run 83

| Pixel 4 XL · 186 seconds | Same phone · 25 minutes after transfer |
| :---: | :---: |
| <img src="photos/ufs-sensors-83.png" width="280" alt="Pixel 4 XL shows 50 application paths, Setup preferences read back, four watchdog beats and a verified launchd job list"> | <img src="photos/ufs-bar-83.png" width="280" alt="iOS 27.2.1 startup bar still displayed after 25 minutes with its leading edge near the middle"> |

[Run 83](hardware.md#2026-12-28--run-83--supervised-startup-past-ten-minutes) kept the iOS watchdog active and preserved the [thermal profile's sensor order](dsu.md#pixel-temperature-inputs). Earlier boots ended at 339 and 369 seconds. This time the leading edge kept advancing beyond both points. The first process had read back the optional Setup preferences. No touch was generated. The photos are rotated 180° and cropped to the same phone. The blue strip is a reflection.

## Faster startup on UFS · runs 86 and 87

| Pixel 4 XL · run 86 at 102 seconds | Same phone · run 87 at 56 seconds |
| :---: | :---: |
| <img src="photos/ufs-clock-86.png" width="280" alt="At 102 seconds 79 processes are running and 10,575 groups have passed verification. The inherited big and prime clocks are 710 and 826 MHz."> | <img src="photos/ufs-clock-87.png" width="280" alt="At 56 seconds 79 processes are running and 10,156 groups have passed verification. The queue depth is 31. The big and prime counters peaked at 2323 and 2419 MHz."> |

Both photos show iOS 27.2.1 on the same system image, SpringBoard PID 31, backboardd PID 65 and a verified launchd job list. The times come from the phone's startup console. They mark comparable samples during startup. A working lock screen requires separate evidence.

[Run 87](hardware.md#2026-12-28--run-87--queued-reads-and-active-clock-control) combined [thermal control and queued reads](dsu.md#performance-profile). The average transfer time per 64 KiB in the preflight fell from 294 µs to 146 µs. The old `IO 9999.9` on the left was a timer bug. Disregard that row. The elapsed time and CPU counters use independent measurements.

## Active thermal control · run 88

| Pixel 4 XL · 42 seconds | Same phone · 159 seconds |
| :---: | :---: |
| <img src="photos/ufs-clock-88.png" width="280" alt="SpringBoard and backboardd running, 79 processes and measured peak CPU group rates of 1786, 2419 and 2842 MHz"> | <img src="photos/ufs-thermal-88.png" width="280" alt="182 processes, 28 live sensors, a 70.5 degree peak on CPU 5's sensor, 11 thermal reductions and zero reductions for missing data"> |

[Run 88](hardware.md#2026-12-28--run-88--thermal-recovery-and-queue-reuse) reached the highest stock frequency in all three groups and then [adjusted the requested rates under load](dsu.md#cpu-clocks-and-cooling). The two photos show the chip reading, the separate battery temperature and the same UI process IDs. The startup console remains visible in both. A process ID alone cannot establish that iOS drew a lock screen.

## Fresh UFS startup · run 89

| Pixel 4 XL · 169 seconds on the console | Same boot · 45 minutes after fastboot |
| :---: | :---: |
| <img src="photos/ufs-fresh-89.png" width="280" alt="SpringBoard, backboardd and DataMigrator are running. The Pixel has verified 30,336 groups with UFS code zero."> | <img src="photos/ufs-bar-89.png" width="280" alt="About 86 percent of the iOS startup bar is filled on the same Pixel 4 XL."> |

[Run 89](hardware.md#2026-12-28--run-89--fresh-ufs-startup-with-clock-control) combined fresh writable data with the 31-slot read queue and active clock control. The first iOS frame replaced the console at about 186 seconds. The bright edge advanced from roughly 48% to 86% between minutes 26 and 45. The blue strip below the bar is a reflection.

## UFS verification · runs 89 and 90

| Pixel 4 XL · run 89 at 100 seconds | Same phone · run 90 at 100 seconds |
| :---: | :---: |
| <img src="photos/ufs-verify-89.png" width="280" alt="11,169 verified groups, 18.0 seconds holding the disk lock, 70 percent in verification"> | <img src="photos/ufs-verify-90.png" width="280" alt="UUID OK, 11,608 verified groups, 7.4 seconds holding the disk lock, 22 percent in Arm verification"> |

Both samples show 79 processes, SpringBoard PID 31, backboardd PID 65 and the same CPU requests. In [run 90](hardware.md#2026-12-28--run-90--arm-verification-and-platform-uuid), the Pixel spent about **60% less time holding the disk lock per verified group**. Neither photo shows an interactive screen.

## First Data Migrator exit · run 91

| Pixel 4 XL · 101 seconds | Same phone · 158 seconds |
| :---: | :---: |
| <img src="photos/ufs-dm-91.png" width="280" alt="The initial Data Migrator PID is 123. The new migration preference and platform UUID checks passed."> | <img src="photos/ufs-exit-91.png" width="280" alt="The first Data Migrator exit shows signal 9, namespace 1, no matched signal request."> |

[Run 91](hardware.md#2026-12-28--run-91--mi-9-migration-record) tested the Mi 9 previous-success record. The amber line links the exit to PID 123. Namespace 1 means Jetsam. The detailed cause was unavailable in this build.

## Vnode capacity · runs 91 and 92

| Pixel 4 XL · run 91 at 251 seconds | Same phone · run 92 at 253 seconds |
| :---: | :---: |
| <img src="photos/ufs-vnodes-91.png" width="280" alt="Data Migrator PID 779 after five exits at 21 watchdog beats."> | <img src="photos/ufs-vnodes-92.png" width="280" alt="The original Data Migrator PID 124 with zero exits and 10,968 vnodes allocated at 21 watchdog beats."> |

Both boots used the same 24B156 system and migration preferences. At 21 watchdog beats, [run 92](hardware.md#2026-12-28--run-92--vnode-capacity-on-the-pixel) still had the original Data Migrator process. The new `VN` line shows that XNU accepted the [32,768 vnode target](dsu.md#vnode-capacity). Both screens show the same CPU requests and UFS code zero.

## Live migration counters · run 93

| Pixel 4 XL · 46 seconds | Same phone · 89 seconds |
| :---: | :---: |
| <img src="photos/ufs-start-93.png" width="270" alt="The Pixel shows the 32,768 vnode target, Setup preferences, UUID, CPU peaks and depth 31."> | <img src="photos/ufs-bar-93.png" width="300" alt="The iOS startup bar with live frame and migration counters. Data Migrator PID 124 and one plug-in wrapper are active."> |

[Run 93](hardware.md#2026-12-28--run-93--fresh-data-with-32768-vnodes) kept the kernel from run 92 and Setup Complete. With both migration records omitted on fresh data, the startup bar returned. The [readout](dsu.md#watching-the-first-frame) shows 18 presentations, five watchdog beats and zero reported UFS errors. The bar can advance with elapsed time, so its length does not measure completed migration work.

## After the bar stopped moving · run 93

| Pixel 4 XL · 4,477 seconds | Same phone · 5,051 seconds |
| :---: | :---: |
| <img src="photos/ufs-plateau-93.png" width="310" alt="Presentation 3,678, heartbeat 444 and one clean wrapper exit."> | <img src="photos/ufs-migration-93.png" width="310" alt="Presentation 3,679, heartbeat 501 and two clean wrapper exits."> |

The Pixel presented one more frame in 9 minutes 34 seconds. The counters show another 57 watchdog beats, one more clean migration wrapper exit and 722 more verified UFS groups. Both photos still show SpringBoard PID 31. The [return report](photos/ufs-return-93.png) showed PID 2875 before Android came back. The [hardware record](hardware.md#the-last-two-bar-samples-and-return-to-android) explains what the camera caught. No lock or home screen was observed.

## SpringBoard loads the display component · run 94

| Pixel 4 XL · 230 seconds | Same phone · 1,815 seconds |
| :---: | :---: |
| <img src="photos/ufs-display-94.png" width="310" alt="Early progress bar with SpringBoard PID 31 and one display registration."> | <img src="photos/ufs-thirty-94.png" width="310" alt="The bar is about two-thirds full. SpringBoard PID 31 remains present at frame 1,058."> |

In the first half hour of [run 94](hardware.md#2026-12-28--run-94--springboard-display-component) SpringBoard registered the [display component](dsu.md#display-completion-on-the-pixel) once. The bar advanced while the last line of both photos showed zero rejected interfaces, zero requests and zero completions.

## SpringBoard watchdog panic · run 94

| Pixel 4 XL · 5,076 seconds | Same phone · 5,454 seconds |
| :---: | :---: |
| <img src="photos/ufs-migration-94.png" width="310" alt="Full startup bar with SpringBoard PID 31, two clean wrapper exits and 503 watchdog beats."> | <img src="photos/ufs-return-94.png" width="310" alt="SpringBoard watchdog panic with two recorded watchdog kills and a third SpringBoard PID of 2887."> |

The bar disappeared and the panel went dark. The [panic report](hardware.md#springboard-watchdog-panic-on-the-pixel) named SpringBoard. The display component registered three times and recorded no mode requests. The phone restarted into Android without an observed iOS lock or home screen.

## Measuring the startup wait · run 95

| Pixel 4 XL · 81 seconds | Same phone · 161 seconds |
| :---: | :---: |
| <img src="photos/ufs-shadow-95.png" width="310" alt="Startup bar with 28 presentations and the first on-device cache estimates."> | <img src="photos/ufs-cache-95.png" width="310" alt="The migration worker has used 0.3 CPU seconds over 78 elapsed seconds. The storage trace has counted 12,022 repeat fills."> |

[Run 95](hardware.md#2026-12-28--run-95--short-ufs-performance-trace) measured eight cache sizes during one physical boot. The [shadow caches](dsu.md#measuring-cache-reuse-and-contention) stored identifiers only. The Pixel kept its 4 MiB read cache, reached the bar and continued presenting frames. This short test ended with a manual restart after the readings were collected.

## Physical cache replay and skin temperature · run 96

<img src="photos/ufs-bench-96.png" width="340" alt="The Pixel reports four matching reads. The 1 GiB passes took 10.844 and 10.708 seconds. The skin sensor reached 29.62 degrees Celsius over 36 samples.">

The Pixel read the same 276,316 pages four times. Both 1 GiB passes beat both 4 MiB passes. The larger cache saved **1.847 seconds per pass** on average. The PM8150L returned 36 skin readings with zero errors. This [standalone test](hardware.md#2026-12-28--run-96--physical-cache-replay) finished without starting iOS and returned to Android automatically.

## Wired charger readback · run 97

<img src="photos/ufs-bench-97.png" width="340" alt="Run 97 shows four matching passes, 36 skin samples, zero sensor errors and a 2000 mA fast charge ceiling in taper state.">

The next [physical replay](hardware.md#2026-12-28--run-97--charger-readback-and-second-cache-comparison) used the Pixel's skin-based CPU limits. The port read the wired charger's configured ceiling. Skin stayed below 30 °C, so the test exercised readback only. All data matched and the larger cache again took less time in both orders.

## LaunchServices on the Pixel · run 98

| Pixel 4 XL · 46 seconds | Same phone · 99 seconds |
| :---: | :---: |
| <img src="photos/ufs-skin-98.png" width="310" alt="The Pixel reports all 28 chip sensors, skin at 31.81 degrees Celsius and CPU peaks of 1786, 2419 and 2842 MHz."> | <img src="photos/ufs-launchservices-98.png" width="310" alt="The iOS startup bar shows the LaunchServices migration bundle, the 1 GiB cache and skin at 34.58 degrees Celsius."> |

[Run 98](hardware.md#2026-12-28--run-98--launchservices-on-the-pixel) combined the measured cache, skin-based CPU limits and migration tracing. The last photo shows the first identified migration bundle with zero observed wrapper failures. The phone returned to Android before a lock screen or a panic report was captured.

## CPU thermal controller interrupts · run 100

| Pixel 4 XL · 52 seconds | Same boot · 297 seconds |
| :---: | :---: |
| <img src="photos/ufs-lmh-100.png" width="310" alt="Pixel startup checks with 28 valid sensors and both hardware limit controllers initialized."> | <img src="photos/ufs-lmh-irq-100.png" width="310" alt="Startup bar with 204 interrupts from the performance controller and an 84.9 degree Celsius peak on channel A8."> |

[Run 100](hardware.md#2026-12-28--run-100--lmh-on-the-pixel) continued past the old 80 °C restart point. The CPU 4–7 controller delivered interrupts to XNU. The [final sample](photos/ufs-migration-100.png) still showed the LaunchServices migration worker after 608 seconds. The owner manually restarted the phone for a comparison.

## Writable APFS Data · run 102

| Pixel 4 XL · 78 seconds | Same boot · 219 seconds |
| :---: | :---: |
| <img src="photos/ufs-data-102.png" width="310" alt="DATA RW NEW after the first APFS remount, 15 system checks passed and Data Migrator active."> | <img src="photos/ufs-register-102.png" width="310" alt="The migration wrapper shows 0.3 seconds of CPU time while LaunchServices uses 171 percent of a core. The two services have opened 264 app and seven extension manifests."> |

[Run 102](hardware.md#2026-12-29--run-102--writable-apfs-data) mounted writable iOS data on the phone's existing DSU allocation. The first stage read back a marker after a clean unmount and remount. The new [service counters](dsu.md#service-counters-below-the-bar) show activity that the old wrapper timer missed. Both photos precede any interactive UI.

## APFS writeback · runs 102 and 103

| Pixel 4 XL · initial Data volume | Same Pixel · reopened Data and revised driver |
| :---: | :---: |
| <img src="photos/ufs-apps-102.png" width="310" alt="Run 102 with A264, 6,173 KiB written by lsd and 1,690 MiB written to Data."> | <img src="photos/ufs-apps-103.png" width="310" alt="Run 103 with A264, 6,173 KiB written by lsd and 77 MiB written to Data."> |

After a manual restart the phone showed [DATA REOPEN](photos/ufs-reopen-103.png). The [updated driver](dsu.md#file-writeback) maps outgoing pages read-only. Both photos show 264 app manifests opened. Data queue time fell from 28.7 to 8.4 seconds. [Run 103](hardware.md#2026-12-29--run-103--reopening-data) reused a partially populated volume, so this comparison includes both changes.

| Same phone · run 102 at 1,030.1 s | Run 103 at 1,030.6 s |
| :---: | :---: |
| <img src="photos/ufs-writes-102.png" width="310" alt="First boot on APFS Data with 80,937 MiB written and 439.3 seconds of Data controller time"> | <img src="photos/ufs-writeback-103.png" width="310" alt="Reopened Data with 309 MiB written and 15.7 seconds of Data controller time"> |

Both screens show LaunchServices migration with 275 extension manifests opened. The [interval comparison](boot-performance.md#sustained-writes-after-275-extension-opens) isolates the period of high write traffic from the initial volume creation.

## LaunchServices database writes · run 103

| Pixel 4 XL · LaunchServices at 1,506.3 s | Same boot · SystemAppMigrator at 1,518.4 s |
| :---: | :---: |
| <img src="photos/ufs-ls-save-103.png" width="310" alt="The bar shows 264 apps, 601 extensions and two database creates and replacements with no tracked error."> | <img src="photos/ufs-after-ls-103.png" width="310" alt="The bar shows SystemAppMigrator in wrapper 715 with one previous wrapper exit and zero recorded failures."> |

The [phone trace](hardware.md#2026-12-29--run-103--reopening-data) showed why the first wrapper appeared idle. LaunchServices did the registration work and reported two successful creates and two replacements of names ending in `.csstore` on Data. The next wrapper started with SpringBoard and backboardd still present. [Run 105](#inside-springboard-startup--run-105) later captured an existing store opening before any observed save.

## SpringBoard migration · runs 94 and 103

| Pixel 4 XL · run 94 at 74 min 39 s | Pixel 4 XL · run 103 at 38 min 9 s |
| :---: | :---: |
| <img src="photos/ufs-plateau-94.png" width="310" alt="Full startup bar with one migration wrapper exit and zero failed exits."> | <img src="photos/ufs-sbmigrator-103.png" width="310" alt="Partly filled startup bar with two clean wrapper exits, 75 database replacements and the SpringBoard migrator open."> |

The earlier boot still showed one wrapper exit when the bar looked full. Run 103 already had two clean exits with part of the bar left to fill. The [exit counters](boot-performance.md#after-the-first-database-save) give a better comparison than bar length. `BND 49 SPRINGBOARD` identifies the migration bundle. The lock screen had yet to appear.

## SpringBoard on reused Data · runs 103 and 104

| Pixel 4 XL · last bar on run 103 | Same boot · watchdog report |
| :---: | :---: |
| <img src="photos/ufs-final-bar-103.png" width="310" alt="Four migration wrapper exits and one failed wrapper, with the original SpringBoard and backboardd still present."> | <img src="photos/ufs-panic-103.png" width="310" alt="SpringBoard watchdog panic after 12,724 presentations. Data Migrator sent signal 9 to wrapper 1118."> |

| Pixel 4 XL · first SpringBoard exit on run 104 | Same boot · watchdog report |
| :---: | :---: |
| <img src="photos/ufs-first-exit-104.png" width="310" alt="Data reopened. First SpringBoard watchdog kill with backboardd 66 still running."> | <img src="photos/ufs-panic-104.png" width="310" alt="SpringBoard watchdog panic with zero presentations, zero migration wrapper exits and zero thermal service exits."> |

[Run 104](hardware.md#2026-12-29--run-104--repeat-on-the-same-data) reused the exact boot image and Data allocation. Time from fastboot to a captured panic fell from **47 min 39 s to 4 min 28 s**. Both runs ended with two SpringBoard watchdog kills a minute apart. Neither reached the lock screen.

## Inside SpringBoard startup · run 105

| Pixel 4 XL · first database read | Same boot · SpringBoard watchdog |
| :---: | :---: |
| <img src="photos/ufs-trace-open-105.png" width="310" alt="One existing store opened for reading before any observed save. The app, extension and framework counters are all zero."> | <img src="photos/ufs-panic-105.png" width="310" alt="SpringBoard watchdog panic with no migration worker exits or presentations."> |

| Last sample before the first SpringBoard exit | Last sample before the panic |
| :---: | :---: |
| <img src="photos/ufs-trace-checkin-105.png" width="310" alt="The retained 120-second sample from SpringBoard 34 with the exit message classified as no successful check-ins."> | <img src="photos/ufs-trace-last-105.png" width="310" alt="The retained 239-second sample from SpringBoard 332, showing the main thread's UIKit and QuartzCore call sites."> |

The [new observer](dsu.md#launch-trace) showed both saved samples during the existing restart delay. [Decoded stacks](boot-performance.md#springboard-before-the-first-frame) place SpringBoard in icon loading, application metadata and view layout on successive launches. The phone reported zero completed presentations. These are diagnostic screens. An iOS lock screen has yet to appear.

## First Setup controls · run 106

**The Pixel 4 XL displayed iOS controls 3 min 40 s after fastboot accepted the image.** The phone reused Data with the [temporary watchdog comparison](dsu.md#temporary-watchdog-comparison). SpringBoard 34 survived the earlier check-in deadlines. Setup 314 became the busiest sampled process.

| Setup running at observer second 186 | First visible controls at 220.2 s from fastboot |
| :---: | :---: |
| <img src="photos/ufs-setup-process-106.png" width="310" alt="SpringBoard 34 and backboardd 65 remain running as Setup 314 leads the CPU sample."> | <img src="photos/ufs-setup-controls-106.png" width="310" alt="A white Home indicator and circled information button appear at the bottom of the dark Pixel display. The laptop screen reflects across the middle."> |

The horizontal band across the middle is a reflection. The two controls at the bottom remained visible past both earlier panic times. They disappeared about 66 seconds after first appearing. [The last trace and hardware log](hardware.md#2026-12-29--run-106--first-setup-controls) document the gap between getting a frame and confirming interaction. The phone returned to Android after a manual restart.

## Two live input services · run 107

| Touchscreen and three usable keys at 48.5 s | Both iOS readers connected at 60.6 s |
| :---: | :---: |
| <img src="photos/ufs-hid-published-107.png" width="310" alt="Pixel showing T-01 K-01 U7 P0 with SpringBoard 31 and backboardd 65."> | <img src="photos/ufs-hid-live-107.png" width="310" alt="The Pixel input row changes to T+0F K+0F U7 P0 in green."> |

The two plus signs on the [input row](touch.md#live-input-row) mean a reader opened each device, received a queue descriptor and registered for notifications. [Run 107](hardware.md#2026-12-29--run-107--two-live-input-services) distinguished those checks from a physical action changing what appears on screen.

| Last input row at 228.9 s | iOS controls at 229.9 s |
| :---: | :---: |
| <img src="photos/ufs-hid-last-107.png" width="310" alt="Both readers are still connected, with SpringBoard 31 and backboardd 65 on the last UFS screen."> | <img src="photos/ufs-hid-screen-107.png" width="310" alt="A white Home indicator and circled information button at the bottom of the Pixel display one second later."> |

The camera caught the change in consecutive frames. The counters stop when the compositor takes over. They cannot confirm the result of an input after that point.

## Side button wake · run 107

| Swipe instruction in Italian | English prompt after a press of the side button |
| :---: | :---: |
| <img src="photos/ufs-swipe-it-107.png" width="310" alt="The Pixel shows Scorri verso l’alto above the Home indicator."> | <img src="photos/ufs-swipe-en-107.png" width="310" alt="The Pixel shows Swipe up to open above the Home indicator after waking."> |

The owner confirmed the side button woke the Pixel. The [camera sequence](hardware.md#2026-12-29--run-107--two-live-input-services) shows the controls disappear and return six seconds later. Neither a swipe nor a tap on the information button opened another screen.

## First queued touchscreen contact · run 108

| Both readers open at 62.3 s | Touchscreen event queued by 74.4 s |
| :---: | :---: |
| <img src="photos/ufs-touch-open-108.png" width="310" alt="The input row reads T+0F K+0F U7 P0 before a tap."> | <img src="photos/ufs-touch-sent-108.png" width="310" alt="After the tap the touchscreen field reads T+1F. SpringBoard and backboardd have the same process IDs."> |

The [touch service](touch.md#live-input-row) accepted a physical contact with the [corrected release handling](touch.md#last-finger-release) in the image. The queue flag alone cannot confirm how iOS handled the tap. [Phone log](hardware.md#2026-12-29--run-108--touch-queue-on-the-pixel).

| Last diagnostics at 263.8 s | Swipe prompt at 275.9 s |
| :---: | :---: |
| <img src="photos/ufs-touch-last-108.png" width="310" alt="The final diagnostic row shows Setup present, both readers connected and the physical contact queued."> | <img src="photos/ufs-swipe-108.png" width="310" alt="An iOS swipe instruction appears above the Home indicator and beside the information button on the physical Pixel."> |

A white screen appeared between these photographs. The owner tried tapping and swiping. Neither action produced a visible response in iOS.

## Interactive Home Screen · run 109

| Lock Screen | SpringBoard with the Stripe Yellow wallpaper |
| :---: | :---: |
| <img src="photos/lock-109.jpg" width="310" alt="The iOS Lock Screen shows a clock and Swipe up to open on the Pixel 4 XL."> | <img src="photos/springboard-109.jpg" width="310" alt="App icons and the Dock appear over the striped wallpaper on the Pixel 4 XL."> |

Run 108 took 276 seconds to show a Setup prompt that ignored swipes. This time the Lock Screen appeared at **50 seconds**. A swipe up opened SpringBoard by **67 seconds**. A second swipe revealed [more apps](photos/page-2-109.jpg). Both runs reused Data. [Times start at fastboot acceptance.](hardware.md#2026-12-29--run-109--interactive-springboard)

### What changed since run 108

- **CPU and storage.** The kernel rewrites verified shared-cache code in RAM to reduce emulation. UFS switched from one lane to two and rechecks transfers before reporting a timeout. The CPU keeps its clock limits through one missed temperature sample.
- **Display and touch.** iOS draws about a third as many pixels at 828 × 1792. The driver scales frames and composes partial updates in RAM. SpringBoard skips Setup, and the corrected [touch records](touch.md#queue-record-format) let iOS track each finger.
- **Graphics.** The image included the Adreno 640 driver and Metal plug-in. GPU startup stopped at [`GPU E5 COMMAND DB`](photos/gpu-109.jpg). Software rendering drew the clock, wallpaper and icons. [Metal acceleration](metal.md) remains in development.

Several changes landed together, so these timings cannot isolate the gain from any one change.

## iOS on the Pixel · run 188

| Lock Screen | Home Screen |
| :---: | :---: |
| <img src="images/lock-screen-188.png" width="310" alt="The iOS Lock Screen at 8:59 with a striped yellow wallpaper, Wi-Fi and a charging battery."> | <img src="images/home-screen-188.png" width="310" alt="The iOS Home Screen with fifteen app icons, the search button and the Dock."> |

These are no longer photographs. The phone sends its own screen [over the USB cable](hands.md), pixel for pixel at 828 × 1792.

### What changed since run 109

- **Graphics.** [Metal](metal.md) on the Adreno 640 replaced software rendering. The panel runs at 90 Hz while something moves and at 60 Hz while nothing does.
- **Radios.** [Wi-Fi](network.md) joins by itself and Safari loads pages. [Bluetooth](bluetooth.md) finds devices. [GPS](gps.md) puts the phone in the right place in Maps.
- **Sensors.** Rotation, compass, light, proximity, steps and Raise to Wake come from the phone's own sensor processor.
- **Speed and heat.** Google's clock rules, heat limits and app launch boost for this phone.

## A day of making it smoother · runs 266 to 269

The version [published on 2026-12-29](https://github.com/AlkalineDevelopment/hakios-coral/commit/4503e8cbcf7d2142a0ac6981c26ce6786cf96be2) and the one of the next day, through the same gestures on the same phone. The first has the icon fix that followed it. Each was started fresh and left alone until 290 seconds after its start. A late frame is one that missed its turn on the 90 Hz panel.

| Late frames in 1000 | Published | Now | |
| --- | ---: | ---: | ---: |
| App Library | 429 | **170** | −60 % |
| Settings, main list | 124 | **62** | −50 % |
| Settings > General | 47 | **32** | −32 % |
| Swiping between home pages | 20 | **14** | −30 % |
| Settings > Apps | 65 | **63** | −3 % |
| Opening and closing apps | 99 | **96** | −3 % |

| Hitches of 35 ms and more | Published | Now | |
| --- | ---: | ---: | ---: |
| Opening the search keyboard | 76 | **11** | −86 % |
| App Library | 92 | **16** | −83 % |
| Settings > Apps | 31 | **13** | −58 % |
| Opening and closing apps | 31 | 35 | +13 % |
| Home pages, Settings and General together | 5 | 9 | |
| **All together** | **235** | **84** | **−64 %** |

The keyboard freezes the screen for **282 ms** when it opens, down from 415 ms (−32 %). In the App Library the same gestures now show 1056 frames, up from 722.

### Where it comes from

Each of these was measured by itself during the day:

| Change | Before | After | |
| --- | ---: | ---: | ---: |
| Reading memory just past the processors' own caches, with their part of the [last cache](smoothness.md#what-helped) on | 125 ns | **53 ns** | −58 % |
| What Settings gets done in a second with that cache, Apps page | 902 million instructions | **964 million** | +7 % |
| GPU time of a frame in Settings, drawn [in tiles](metal.md#drawing-in-tiles) | 6.6 ms | **4.8 ms** | −27 % |
| The same in the App Library | 9.4 ms | **7.9 ms** | −16 % |
| The same while apps open | 6.1 ms | **5.2 ms** | −15 % |
| Wakes of the kernel's own threads per frame | 77 | **32** | −58 % |
| of these, Bluetooth's receiver | 47 | **2** | −96 % |
| A screenshot [over the cable](hands.md) | 6.1 s | **0.3 s** | 20 times faster |

What helped, what did not, and how it is measured is on the page about [smoothness](smoothness.md).
