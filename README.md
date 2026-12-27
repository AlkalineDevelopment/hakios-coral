# HakiOS for Google Pixel 4 XL

An experimental native XNU port for **Pixel 4 XL (coral)**, targeting iOS 27 on the Snapdragon 855. [On a real handset](docs/hardware.md), XNU 12377.121.6 mounted an APFS RAM disk, started our test program as PID 1 and ran a child that exited successfully.

Three consecutive boots displayed the test program's 1440 × 3040 IOSurface and returned to stock Android without intervention. The [latest memory test](docs/memory.md) ran XNU with **5,119 MiB and all eight CPUs**. [Reproduce the kernel and graphics tests locally](docs/direct.md).

**Development only.** The phone runs our open first process. The [system volume test](docs/userspace.md) mounted three read-only APFS containers and matched 15 files on both [iOS 27.2](docs/gallery.md#ios-272-volume-reads--run-30) and [iOS 27.2.1](docs/gallery.md#ios-2721-volume-reads--run-31). In [six Mac QEMU boots with a clean upstream kernel](docs/qemu-reference.md), Apple’s launchd ran early startup tasks until the cache loader reported `Unable to find AMFI`. SpringBoard and Settings have yet to start. XNU has no access to the phone's internal storage in these tests. Do not flash the timed image.

| QEMU · iOS 27.2.1 volume reads | Pixel 4 XL · run 31 |
| :---: | :---: |
| <img src="docs/system-24B156-qemu.png" height="430" alt="QEMU matching 15 iOS files from read-only mounts"> | <img src="docs/photos/system-31.png" height="430" alt="Pixel 4 XL showing APFS READ PASS, 15 files matched, and CPU feature masks"> |

The [kernel profile](docs/userspace.md#checking-the-boot-profile) checks the active board and boot settings. [Runs 32 and 33](docs/hardware.md#usb-timing-evidence) provide USB timing evidence. [Run 34](docs/gallery.md#kernel-profile-on-hardware--run-34) shows all six checks passing on the phone using the same image as run 33.

See the [camera gallery](docs/gallery.md) and [hardware results](docs/hardware.md) for the earlier [button](docs/buttons.md), display and input milestones.

| QEMU · emulated framebuffer | Pixel 4 XL · camera photo |
| :---: | :---: |
| <img src="docs/xnu-13-qemu.png" width="234" alt="QEMU running the open XNU graphics test"> | <img src="docs/photos/xnu-13.png" width="234" alt="Photo of a real Pixel 4 XL showing XNU OK, APFS and exit code zero"> |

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

```sh
brew install gawk llvm lld python@3.12 xz autoconf automake qemu dtc lz4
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
