# RAM boot through a temporary Linux loader

The Pixel bootloader accepted a 180 MiB transfer and then refused to boot the image. Its reported 256 MiB maximum applies to downloads. [Attempt 37](hardware.md#2026-12-27--attempt-37--external-ram-disk-rejected) did not establish a usable boot image limit. Neither figure measures space on the 128 GB [UFS device](storage.md).

A 64 MiB Android v2 container starts a small Linux kernel and initramfs. Linux runs a single program, [the relay](../relay/init.c). It checks the live board, both memory banks, firmware reservations, CPUs and timer. It retires the consumed initramfs properties in its copy of the FDT. It passes the resulting device tree and the selected ARM64 Image to the Coral loader via kexec. XNU then runs natively. Linux is gone by this point.

| Mode | How XNU reaches RAM | Hardware evidence |
| --- | --- | --- |
| `bundle` | The first image contains the compressed second stage. | [Run 46](hardware.md#2026-12-27--run-46--linux-to-xnu-in-ram) |
| `usb-image` | A temporary FunctionFS receiver accepts exactly one matching Image after Linux has started. | [Run 47](gallery.md#two-stage-ram-boot--run-47) |

The Linux USB serial is `coralram`. The receiver implements a few fastboot queries and a single bounded download. There is no shell, flash command, file retrieval or partition access. A build-time manifest fixes the byte count and SHA-256. The host cannot select a load address. The hash checks transfer integrity against the local build. It does not provide a verified boot chain. These experiments require a previously unlocked development handset and supervision. Do not install the relay.

## Reproduce the local checks

Use the [macOS lab setup](direct.md) with the arm64 Docker container running and QEMU, coreutils, lz4, libfdt and Python 3.12 available. First build and verify a [system image](userspace.md#run-the-phone-profile-in-two-emulators) for iOS 27.2.1. The commands below use the checked ARM64 Image from that build. They do not contact a phone.

```sh
bash lab/relay.sh kernel
bash lab/relay.sh bundle
bash lab/relay.sh usb-image
bash lab/relay.sh check
```

Each build replaces the private files under `$CORAL_LAB/artifacts/relay`. The kernel build uses Google's [4.14 Pixel source at 6ef2550](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/), a [configuration delta](../relay/floral.patch) and a [devfreq cleanup fix](../relay/devfreq.patch). The latter leaves final object destruction to the release callback. The build omits UFS, MMC, modules and USB storage. An independent clean build produced the same kernel configuration as run 47. Build identifiers can change the binary hash.

The [Linux display diagnostic](../relay/panel.c) checks the live Coral panel and the reserved firmware buffer before drawing. No Linux display driver claims the two MDP ports. The relay keeps the firmware display clocks, supplies and bus bandwidth until handoff. Without the bandwidth request the screen stopped updating around late initialization.

The Cortex-A76 VM executes the audited Linux Image twice. A test init checks USB framing over a socket pair, verifies a known SHA-256 digest, rejects a one-byte change and passes the FDT to a small arm64 test through kexec. The production init must reject the virtual board before it can open USB. The VM does not emulate the physical cable or Qualcomm display bus. Check the original second-stage image separately with the [phone fixture](userspace.md#run-the-phone-profile-in-two-emulators). Only a live run demonstrates the entire path.

Logs, user-supplied restore data, compiled images and camera originals stay in the private lab. The gallery contains cropped phone photographs and QEMU frames.
