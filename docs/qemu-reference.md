# HakiOS on the Mac without the Pixel kernel changes

**27 December 2026 UTC · No lock screen.** Apple's `launchd` started in all six full-disk tests. Its cache loader reported `Unable to find AMFI` and XNU panicked. Each of three fresh kernel builds started Apple programs from both iOS 27.2 and 27.2.1. This reproduces the [Coral-enabled kernel’s failure](userspace.md) without any Pixel board code.

| HakiOS open graphics test | iOS 27.2.1 early startup tasks |
| :---: | :---: |
| ![QEMU framebuffer with the upstream shell's color pattern](images/qemu-upstream-control.png) | ![QEMU console showing Apple launchd running early startup tasks](images/qemu-upstream-launchd.png) |

These are original 800 × 600 QEMU captures from two different boots. The right frame shows the console before the fatal event. [Machine-readable results](evidence/qemu-reference.json) include the capture digests, the serial line numbers and the two repeat runs. No device identifiers, raw logs or restore files are included.

## What the experiments established

| Guest | What ran | Observation |
| --- | --- | --- |
| Open HakiOS | Upstream APFS test shell, four Cortex-A76 CPUs | A tap and Volume Up produced four ordered events. The shell drew a test pattern. |
| Volume check | Four Cortex-A76 CPUs, full read-only disk, local mount helper | Each release matched 15 of 15 files across three volumes. |
| Apple startup | Four QEMU `max` CPUs with pointer authentication, same disk and mount helper | Apple's bootstrapper started. PID 24 exited and the kernel panicked on both releases. |

| iPhone 11 restore | 4 KiB blocks read in the volume check | 4 KiB blocks read during startup | Traced writes | Time to panic |
| --- | ---: | ---: | ---: | ---: |
| 27.2 · 24B119 | 1,553 | 25,438 | 0 | 19 s |
| 27.2.1 · 24B156 | 1,558 | 25,357 | 0 | 19 s |

Each count is the number of distinct blocks on the system disk in a separate run. Times are host seconds measured by the upstream runner. All six startup attempts stopped at the panic before the 900-second timeout. No evidence placed SpringBoard or backboardd on screen.

### What the error says

The logs answer three separate questions.

1. **Did the loader receive the device identity?** Yes. The generic loader build warned about a placeholder. In each disk boot the payload supplied the iPhone 11 tree, the platform reported `N104AP` and the System and System Cryptex labels matched the requested build. Apple's startup code also reported `n104ap`.
2. **Did the Apple files match?** The IPSW checksums and manifests matched the [pinned input records](../tools/ipsw_inventory.py). On macOS, strict code signature verification succeeded for [five executables and two lists](../tools/ios_checks.py) per build. The guest read the original lists and their detached signatures. The file checks cover selected transfers. Only the Mac performed those signature checks.
3. **Where did the guest stop?** In the 24B156 sample, the kernel announced its AMFI stand-in on line 102, Apple's bootstrapper printed its banner on line 256 and the cache loader started on line 545. It printed the original job list and signature paths on line 551, aborted on line 552 and appeared in the panic on line 559. The log has no explicit signature rejection. A kernel policy banner by itself does not establish that a client can obtain the service it needs.

[Scion's iOS 27 port](https://github.com/Scion-Project/xnu/pull/59) also recorded this exact cache-loader error on a particular kernel revision. An [iPhone QEMU issue](https://github.com/TrungNguyen1909/qemu-t8030/issues/21) mentions the same process but reports a different failure, `SIGKILL`. Neither report establishes a common configuration fix for this guest.

## What matches upstream

The [HakiOS status table](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/README.md#L3-L20) reports a 24B119 lock screen in QEMU. The repository distributes source and an [open shell](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/Documentation/qemu.md#L33-L50). The [online QEMU walkthrough](https://hackios-web.vercel.app/en/docs/getting-started/qemu) uses a 16.5 restore for its Apple example. An [Apple IPSW](https://support.apple.com/guide/apple-configurator-mac/update-devices-cad789a3f0bd/mac) supplies device restore components. QEMU's [virt](https://www.qemu.org/docs/master/system/arm/virt.html) is a generic ARM machine. It supplies no iPhone boot ROM or iOS services.

* **Upstream build** — a clean checkout at `af2c2899` with the upstream loader, XNU 12377.121.6, both built-in boards and the default kernel configuration. No Coral overlays, device package or custom kernel settings. QEMU 11.2.0 ran on an Apple Silicon Mac with Xcode 27.3 and edk2 firmware. The VM had GICv3, four processors, TCG, 10 GiB assigned memory, a framebuffer, keyboard, tablet and an isolated virtual NIC. The [loader's memory window and panic reservation](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/arch/arm64/boot/src/conventions.h#L18-L37) explain the 7,935 MiB XNU reported.
* **System image** — upstream describes a prepared RAM image. Here a [small open process](../user/stage.c) mounted the three complete APFS containers on a read-only virtio disk, supplied a temporary RAM-backed `/private/var` and executed the original `/sbin/launchd`. The [CPU probe](../tests/reference_cpu.S) reported neither pointer authentication feature group on this QEMU Cortex-A76 model. The `max` model reported both, so we used it for the Apple programs.
* **Still unknown** — whether the reported upstream lock screen can be reproduced using these original Apple inputs with verification intact. The [upstream security notes](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/SECURITY.md#L1-L7) describe substitutes for parts of the Apple platform. These runs establish neither Apple's full trust chain nor a working phone configuration. No changes were made to the Pixel.

## Reproduce on an Apple Silicon Mac

Use the [Mac build dependencies](direct.md#reproduce-on-an-apple-silicon-mac) with an iPhoneOS SDK and GNU coreutils. This experiment runs native QEMU on the Mac. It does not require Docker, ADB, a phone or a graphical session.

```sh
brew install coreutils
export PATH="$(brew --prefix python@3.12)/libexec/bin:$PATH"
export CORAL_LAB="$HOME/Developer/coral-lab"
bash lab/common.sh fetch
bash lab/reference-vm.sh control
```

The open control requires no IPSW. For the disk tests, place authorized restores in the [private input directories](userspace.md#reproduce-on-the-mac) and prepare them once per mount session.

```sh
python3 tools/ios_inputs.py 24B119
python3 tools/ios_inputs.py 24B156
bash lab/reference-vm.sh both
```

[The runner](../lab/reference-vm.sh) accepts either build number individually. Each invocation builds in a fresh `$CORAL_LAB/private/refvm.*` directory. Keep those directories private. Each case has a serial log, framebuffer capture, observed device inventory and `evidence.json`. The disk tests also record the block trace and upstream runner status.

The control returns **0** on success. The full experiment returns **3** for the reproduced cache-loader panic, even when the upstream runner returns 0 because its stop condition matched. Investigate other failures separately. An unfamiliar outcome requires reviewing the guest log and image. The [evidence reader](../tools/vm_evidence.py) never declares a lock screen automatically.
