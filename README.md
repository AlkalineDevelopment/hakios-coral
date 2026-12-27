# HakiOS for Google Pixel 4 XL

An experimental native XNU port for **Pixel 4 XL (coral)**, targeting iOS 27 on the Snapdragon 855. [On a real handset](docs/hardware.md), XNU 12377.121.6 mounted an APFS RAM disk, started our test program as PID 1 and ran a child that exited successfully.

Three consecutive boots displayed the test program's 1440 × 3040 IOSurface and returned to stock Android without intervention. The [latest memory test](docs/memory.md) ran XNU with **5,119 MiB and all eight CPUs**. [Reproduce the kernel and graphics tests locally](docs/direct.md).

**Development only.** [Run 36](docs/gallery.md#running-apples-vm_stat--run-36) launched Apple's `/usr/bin/vm_stat` from the iOS 27.2.1 System volume on the Pixel. The original arm64e program reported 16 KiB pages and exited with status 0. The phone automatically returned to Android on slot A. The open first process drew the result and handled the reset. XNU had no access to the phone's internal storage. Do not flash the timed image.

| QEMU · audited phone image | Pixel 4 XL · run 36 |
| :---: | :---: |
| <img src="docs/vmstat-qemu.png" height="430" alt="QEMU showing a successful arm64e child process"> | <img src="docs/photos/vmstat-36.png" height="430" alt="Pixel displaying PID 2, wait status 0 and the page size from vm_stat"> |

The [hardware record](docs/hardware.md) and [gallery](docs/gallery.md) distinguish reads of system files from execution. See [user space](docs/userspace.md) for the RAM disk and separate full-disk VM tests. A working SpringBoard and lock screen have yet to be demonstrated.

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
