# HakiOS for Google Pixel 4 XL

An experimental native XNU port for **Pixel 4 XL (coral)**, targeting **iOS 27.2.1 (24B156)** on the Snapdragon 855. XNU reads the iOS system volume from the phone’s UFS storage. All phone tests use temporary boots. **Do not flash the test images.**

The Pixel 4 XL **boots all the way into iOS**. Swiping up on the Lock Screen opens [SpringBoard](docs/gallery.md#interactive-home-screen--run-109), where you can swipe between pages of app icons over the striped wallpaper. The interface uses software rendering while [Metal acceleration](docs/metal.md) is in development.

<img src="docs/photos/springboard-109.jpg" width="320" alt="The Pixel 4 XL displaying the iOS Home Screen with app icons, the Dock and yellow striped wallpaper">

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

[Browse the boot photos](docs/gallery.md) · [Hardware log](docs/hardware.md) · [Storage tests](docs/storage.md) · [Memory map](docs/memory.md) · [Screen and touch over the cable](docs/hands.md) · [Wi-Fi and the open network rule question](docs/network.md) · [Bluetooth](docs/bluetooth.md) · [GPS](docs/gps.md) · [90 Hz target](docs/display.md#native-90-hz-target)
