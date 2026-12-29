# HakiOS for Google Pixel 4 XL

An experimental native XNU port for **Pixel 4 XL (coral)**, targeting **iOS 27.2.1 (24B156)** on the Snapdragon 855. The current goal is to run SpringBoard on the phone with the system volume on UFS. All phone tests use temporary boots. **Do not flash the test images.**

**The Pixel displayed the Home indicator and information button on two physical boots.** [Run 106](docs/gallery.md#first-setup-controls--run-106) reached them in 3 min 40 s. [Run 107](docs/gallery.md#two-live-input-services--run-107) reached them in 3 min 50 s with both the touchscreen and side keys connected to iOS event readers. The side button woke the screen and brought back the multilingual **Swipe up to open** prompt. Swiping and tapping the information button produced no visible response. **The Home Screen remains unverified.**

Both runs reused writable Data and temporarily omitted the iOS service watchdog. See the [physical measurements](docs/boot-performance.md#kernel-time-on-the-first-setup-screen) and the [supervised comparison](docs/gallery.md#inside-springboard-startup--run-105).

The [direct boot](docs/dsu.md) uses a read-only 14.4 GiB System image and a separate 2 GiB Android DSU allocation for Data. **The Data profiles write to storage even though the boot image is temporary.** Android stays the default and DSU stays disabled.

[Run 77](docs/gallery.md#native-xnu-reads-ufs--run-77) established the [native read path](docs/storage.md#native-xnu-reads--run-77) and showed all 28 SoC temperature inputs updating independently of the startup timer.

[Run 83](docs/gallery.md#supervised-ufs-startup--run-83) kept the startup bar moving for over 25 minutes with watchdogd active. Earlier trials stopped at the thermal watchdog. The Pixel now [publishes 26 temperature products](docs/dsu.md#pixel-temperature-inputs) and reads back an optional Setup preference on a fresh data volume.

[Run 87](docs/gallery.md#faster-startup-on-ufs--runs-86-and-87) verified 31 simultaneous UFS reads. With [active thermal control](docs/dsu.md#performance-profile), [run 88](docs/gallery.md#active-thermal-control--run-88) reached all three stock CPU frequency limits. [Run 89](docs/gallery.md#fresh-ufs-startup--run-89) combined both features on fresh data and reached the iOS startup bar at about 186 seconds. **An interactive lock or home screen remains unverified.**

[Run 90](docs/gallery.md#ufs-verification--runs-89-and-90) confirmed hardware-accelerated verification and a working platform UUID on the Pixel. At the same 100-second checkpoint, time holding the disk lock per verified 64 KiB group fell from 1.61 ms to 0.64 ms.

The Pixel now starts XNU with a [32,768 vnode target](docs/dsu.md#vnode-capacity) for its filesystem caches. At 21 watchdog beats, [run 92](docs/gallery.md#vnode-capacity--runs-91-and-92) showed zero Data Migrator exits compared with five on the previous boot.

[Run 93](docs/gallery.md#after-the-bar-stopped-moving--run-93) showed migration activity behind a stationary bar. In [run 94](docs/gallery.md#springboard-watchdog-panic--run-94) the Pixel reached the bar by 88 seconds. At about 91 minutes the phone reported a **SpringBoard watchdog panic** and restarted into Android. No iOS lock or home screen was observed.

[Run 95](docs/gallery.md#measuring-the-startup-wait--run-95) reached the bar by 81 seconds and measured storage contention, cache reuse and migration CPU time in a single short phone test. The late SpringBoard watchdog failure remains open.

Two [physical storage tests](docs/boot-performance.md#real-cache-and-lock-measurements) measured **14.8% less time in reads** with a 1 GiB cache. [Run 98](docs/gallery.md#launchservices-on-the-pixel--run-98) used it during iOS startup with the Pixel’s skin thermistor and CPU limits. The startup bar appeared and the trace identified the LaunchServices migration bundle. The phone returned to Android without a captured panic or an interactive iOS screen.

XNU 12377.121.6 runs with [5,119 MiB and all eight CPUs](docs/memory.md). Earlier tests displayed a native 1440 × 3040 IOSurface, tracked touch and read three iOS volumes. [Reproduce the kernel and graphics tests locally](docs/direct.md).

| Pixel 4 XL · UFS startup checks | Same boot · iOS startup bar |
| :---: | :---: |
| <img src="docs/photos/ufs-reopen-103.png" height="430" alt="The Pixel displays DATA REOPEN with both UI services and Data Migrator active"> | <img src="docs/photos/ufs-apps-103.png" height="430" alt="The same boot after 264 distinct app manifest opens and 77 MiB written on Data"> |

[Run 36](docs/gallery.md#running-apples-vm_stat--run-36) launched Apple's original arm64e `/usr/bin/vm_stat` from iOS 27.2.1 on the Pixel. It reported 16 KiB pages and exited with status 0. Our test program drew the result and reset the phone. Android returned on slot A. XNU had no access to internal storage.

**Earlier two-stage RAM boot.** The Pixel bootloader reports a 256 MiB download limit. A temporary [Linux loader](docs/relay.md) received a 347 MiB disk over USB and handed it to XNU for the [run 48 utility test](docs/gallery.md#ram-disk-above-the-bootloader-limit--run-48). In [run 49](docs/hardware.md#2026-12-27--run-49--timed-startup), the Pixel verified a **1.56 GiB startup disk**, displayed a scrolling console and returned to Android on slot A.

**In the Cortex-A76 VM**, iOS 27.2.1 reached the Apple startup logo with a full disk. The [earlier comparison](docs/gallery.md#ios-startup-bar--run-59) shows the first 1440 × 3040 frame from a separate run with a packed RAM disk.

See [user space](docs/userspace.md) for the different boot paths and the [gallery](docs/gallery.md) for screenshots and phone photographs.

## All eight CPUs

The [loader](docs/smp.md#performance-first-boot) started XNU on physical core 7. Eight user threads verified 2 GiB across all eight CPUs, including the original boot CPU. [Each CPU checked its own ID](docs/smp.md) and the scheduler reported eight active cores. The join mask of 255 has one bit for every core. Continuous load and power management need separate tests.

| QEMU · eight cores | Pixel 4 XL · run 29 |
| :---: | :---: |
| <img src="docs/prime-qemu.png" height="438" alt="Firmware fixture with eight active CPUs"> | <img src="docs/photos/prime-29.png" height="438" alt="Pixel photographed running XNU on eight CPUs, with a join mask of 255"> |

## Touch and buttons

The Pixel's [ST FTM5 touchscreen](docs/touch.md) and [all three hardware buttons](docs/buttons.md) delivered input to our program under XNU. The operator drew the smiley below, then tapped the screen. The [live result](docs/hardware.md#2026-12-26--run-19--live-contact-tracking) was **TOUCH PASS** with 1,065 contact events.

| QEMU · synthetic tap and drag | Pixel 4 XL · finger drawing before the final tap |
| :---: | :---: |
| <img src="docs/swipe-qemu.png" height="456" alt="Emulator renders a scripted check mark"> | <img src="docs/photos/drawing-19.png" height="456" alt="Photo of the real Pixel showing a hand-drawn smiley"> |

[Browse the boot photos](docs/gallery.md) · [Hardware log](docs/hardware.md) · [Storage tests](docs/storage.md) · [Memory map](docs/memory.md) · [90 Hz target](docs/display.md#native-90-hz-target)

## Build the board into HakiOS

Use a Mac with full Xcode, an iPhoneOS SDK and Homebrew. Keep downloaded sources, build products and private logs outside this checkout.

For an existing [writable APFS Data](docs/dsu.md#writable-apfs-data) installation, build the temporary package locally with `bash lab/phone-dsu.sh data-trace` after preparing the private inputs. Building leaves the phone untouched. Booting that profile writes to the DSU data allocation. The [volatile profile](docs/dsu.md#supervised-startup) keeps changes in RAM. The older smoke test below is optional.

```sh
brew install gawk llvm lld python@3.12 xz autoconf automake qemu dtc lz4 zstd openssl@3
bash lab/common.sh fetch
bash lab/common.sh check
bash lab/common.sh kernel
bash lab/common.sh smoke
```

The smoke test uses QEMU with a Cortex-A76 CPU, 6 GiB of guest RAM and the open HakiOS test root. Its PID 1 is a small test shell named `launchd`. No Apple userspace or phone connection is needed. See [status](STATUS.md) for evidence and limits.

## Credits

This project builds against [HakiOS common](https://github.com/oosexgang/hakios-xnu-kernel) and Apple's open-source XNU. Board work draws on [ios-coral](https://github.com/tutpyhoon/ios-coral/tree/coral-flame-port/coral), [ios-flame](https://github.com/NWylynko/ios-flame), [Flame diagnostics](https://github.com/dimasmds/ios-flame), [Mi 9 Cepheus](https://github.com/not-exyy/hackios-xnu-kernel-cepheus), [Project Relish](https://github.com/project-relish/ProjectRelish), [Guacamole](https://github.com/coreycusick/ios-guacamole), [Sunfish](https://github.com/lopro104/hakios_device_google_sunfish) and [Linux on Coral](https://github.com/HemangKumawat/omarchy-mobile-coral).

Independent research project. Apple and Google do not sponsor it. Supply your own authorized software. Keep firmware, device dumps, personal logs, proprietary files and credentials out of Git.

## Display and memory diagnostic

[Build and test the standalone Pixel loader](docs/display.md). The test runs the same ARM64 code under QEMU with Coral and Flame device trees. Temporary device tests are supervised separately. No command in this guide unlocks or flashes a phone.
