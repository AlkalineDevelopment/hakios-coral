# Bring-up status

## 2026-12-26

* The HakiOS base is pinned at `af2c28996adea7dabcc63fe323a8170e1e8b9dd3`. Apple XNU is `xnu-12377.121.6` at `ac9718fb1af618d5ce8678d0dc6e8a58f252216f`.
* Built the unmodified kernel with Xcode 27.3 on Apple Silicon and with LLVM 19 in local ARM64 Docker. The Mac kernel reached the open APFS root in QEMU with a 6 GiB guest. Under TCG, PID 1 spawned two children which both exited 0. Under HVF the first child received signal 10. Use TCG for now.
* Upstream `make check` fails on this revision. The Mac's system Bash lacks `mapfile`. Linux lint reports stale Metal paths and a ShellCheck warning. The generated boot-argument reference also differs from the checked-in copy. Run the individual targets to see independent results.
* The external Coral package passes upstream board validation and header generation. Its SoC file describes the interrupt controller, CPU layout and PSCI. The boot path is Google's Android boot image v2 protocol. The generic UEFI loader alone is insufficient.
* The built-in QEMU platform booted our board-enabled kernel through UEFI. The open test root ran a child that returned zero. Both this and the stock Linux build reached a console on the Mac.
* [Display probe 01](docs/hardware.md) ran on a real Pixel 4 XL. The live map cleared the candidate window and Android came back after the timed restart. This image did not contain XNU.

* [XNU test 02](docs/hardware.md) through the direct Android bootloader entry ran the APFS, PID 1 and child checks on the Pixel. It stopped at the first timed sleep. The same image stalled on the same line in QEMU after correcting the timer wiring to match SM8150. Stock Android returned after a manual restart.

Reproduce the display test locally with the [QEMU instructions](docs/display.md). The next test checks the IOSurface swap and automatic restart with the timer on INTID 19.
