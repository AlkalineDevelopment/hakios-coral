# Direct XNU boot on Coral

Google's Android bootloader (ABL) loads a Linux-format ARM64 Image. The program in that Image inspects the live flattened device tree, prepares the pinned HakiOS XNU kernel and RAM disk, writes XNU boot arguments and a small Apple device tree, and enters the kernel directly. Android and Linux do not run underneath it. See the [physical tests](hardware.md).

## Reproduce on an Apple Silicon Mac

Use full Xcode with an iPhoneOS SDK, the command line tools, Homebrew and Docker Desktop. The lab was tested with Xcode 27.3, a 12 GiB ARM64 Docker VM, Python 3.12, Homebrew LLVM 23 and Debian trixie. Default output is `~/Developer/coral-lab`. Set `CORAL_LAB` to an absolute path without spaces outside Git for a separate lab. The checkout itself can contain spaces.

```sh
brew install gawk llvm lld python@3.12 xz autoconf automake qemu dtc lz4 zstd ffmpeg openssl@3
export PATH="$(brew --prefix python@3.12)/libexec/bin:$PATH"
bash lab/common.sh fetch
bash lab/common.sh check
python3 tools/inputs.py
bash lab/ramkernel.sh
bash lab/ramroot.sh
bash lab/arm64.sh virt
python3 tools/boot_xnu.py
bash lab/arm64.sh xnu
python3 tools/bootimg.py --kind xnu
bash lab/verify.sh
```

The first boot uses stock QEMU with serial logging, HVC and virtual timer INTID 27. The code checks the actual kernel release, board and SoC, CPU count, memory, APFS device, child process and frame. Counter frequency and GIC addresses differ from the phone. The second build uses SMC, no UART, the 19.2 MHz counter and the SM8150 GIC addresses and timer interrupt. The audit decompresses the packaged bytes and compares them with the original ARM64 Image. Both builds use one core, 16 KiB kernel pages, the same XNU binary, and a 4 MiB APFS root. The host tests use Apple Clang with AddressSanitizer and UndefinedBehaviorSanitizer. Leave Homebrew LLVM off the global PATH. The cross-build scripts select it locally.

### Verify the hardware image in a local Linux VM

```sh
bash lab/linux.sh image
bash lab/linux.sh setup
bash lab/linux.sh qemu
bash lab/gic.sh
bash lab/phone-vm.sh
```

Docker builds the ARM64 emulator from Debian's QEMU 10.0.13 sources. The recipe checks the original virt.c hash, moves PCI out of the way of the GIC, configures SMC and remaps the timer interrupts. A dedicated container and volume retain build tools and objects. The setup script transfers the pinned public common revision, mounts the pinned SDK read-only, and gives the guest no host USB connection. The externally named container, volume and image can be selected with `CORAL_CONTAINER`, `CORAL_VOLUME` and `CORAL_IMAGE`.

The second emulator receives exactly `artifacts/xnu/Image.audited` with a synthetic live tree, under TCG. It first exercises independent reservation conflicts on the first and final pages and in the proposed DMA space and requires the loader to park with the viewport and guards unchanged. With the original clear map, it compares all 17,510,400 viewport bytes to the serial-checked run and checks memory guards. It exits on reset. The kernel still gets only the validated window within the guest. Both runs have a development-only `--quick` option which omits reset verification. Neither emulator executes ABL or validates Qualcomm firmware behavior.

<img src="images/xnu-13-qemu.png" width="310" alt="QEMU screenshot showing the XNU test client's APFS, CPU, process and graphics results">

See the [side-by-side Pixel photograph](gallery.md) for the same test on hardware. The kernel's APFS implementation mounts md0. XNU looks for `/sbin/launchd`, so the two open test executables use that name and `/sbin/coral-check`. Neither is Apple's launchd. The parent asks the HakiOS IOKit services for a 1440 × 3040 IOSurface, paints a CPU-rendered result, swaps it into view, waits 45 seconds and requests a reset. There is no GPU acceleration or iOS system UI in this test.

## Limits

* `artifacts/xnu/coral-xnu.img` is a 64 MiB v2 temporary image for an owner-unlocked production Pixel 4 XL. Build timestamps, root volume identities and fresh entropy can change its SHA-256. Record the actual digest, protect unpublished artifacts and use the same file for each run of a repeatability test.
* The [memory profile](../loader/profile.h) requires the complete [bank and pool checks](memory.md) on every boot. Its window extends from 0xc0000000 up to 0x200000000, exclusive. The 1 MiB panic area leaves 5,119 MiB including XNU, the RAM disk, tree and arguments. Early tests used 1,023 MiB. Runs 13–23 used 2,815 MiB and run 24 used 4,095 MiB. QEMU virt RAM starts one GiB below the phone's lowest bank. These direct tests map 7,424 MiB in QEMU to cover the same physical addresses plus a 256 MiB margin. The 6 GiB baseline remains separate. The loader never hands the extra guest memory to XNU.
* The commands above only build and emulate. Never persist this timed diagnostic. A mismatch or hardware fault can park the CPU before any reset path runs. A physical test needs a verified stock recovery package, a visible display, an unlocked and identified device, and a way to force a restart.
