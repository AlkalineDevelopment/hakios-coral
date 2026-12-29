# RAM boot through a temporary Linux loader

The Pixel bootloader accepted a 180 MiB transfer and then refused to boot the image. Its reported 256 MiB maximum applies to downloads. [Attempt 37](hardware.md#2026-12-27--attempt-37--external-ram-disk-rejected) did not establish a usable boot image limit. Neither figure measures space on the 128 GB [UFS device](storage.md).

A 64 MiB Android v2 container starts a small Linux kernel and initramfs. Linux runs a single program, [the relay](../relay/init.c). It checks the live board, both memory banks, firmware reservations, CPUs and timer. It retires the consumed initramfs properties in its copy of the FDT. It passes the resulting device tree and the selected ARM64 Image to the Coral loader via kexec. XNU then runs natively. Linux is gone by this point.

| Mode | How XNU reaches RAM | Hardware evidence |
| --- | --- | --- |
| `bundle` | The first image contains the compressed second stage. | [Run 46](hardware.md#2026-12-27--run-46--linux-to-xnu-in-ram) |
| `usb-image` | A temporary FunctionFS receiver accepts exactly one matching Image after Linux has started. | [Run 47](hardware.md#2026-12-27--run-47--second-stage-over-usb) |
| `usb-disk` | Linux carries the XNU Image. A separately verified disk goes straight to the resident md0 location. | [Run 48](gallery.md#ram-disk-above-the-bootloader-limit--run-48) |
| `usb-startup` | The same transfer supplies the timed launchd profile with its larger disk. | [Run 49](hardware.md#2026-12-27--run-49--timed-startup) |

The Linux USB serial is `coralram`. The receiver implements a few fastboot queries and a single bounded download. There is no shell, flash command, file retrieval or partition access. A build-time manifest fixes the byte count and SHA-256. The host cannot select a load address. The hash checks transfer integrity against the local build. It does not provide a verified boot chain. These experiments require a previously unlocked development handset and supervision. Do not install the relay.

### How to tell what is loading

* `SHA256 OK` confirms that the complete USB payload matched the manifest.
* `LOADING IMAGE` means Linux is preparing the kexec segments. This can take longer than the transfer. Since [run 51](hardware.md#2026-12-27--run-51--wider-apfs-coverage), disk builds start a separate Linux task that reports elapsed time every 30 seconds and requests a normal restart at four minutes. A kernel stall can prevent that task from running.
* `ENTERING XNU` means the load syscall returned successfully. The relay stops and reaps the timer task before requesting the kexec reboot. Only XNU can arm the subsequent 420-second restart.

## Reproduce the local checks

Use the [macOS lab setup](direct.md) with the arm64 Docker container running and QEMU, coreutils, lz4, zstd, libfdt and Python 3.12 available. First build and verify a [system image](userspace.md#run-the-phone-profile-in-two-emulators) for iOS 27.2.1. The commands below use the checked ARM64 Image from that build. They do not contact a phone.

```sh
bash lab/relay.sh kernel
bash lab/relay.sh bundle
bash lab/relay.sh usb-image
bash lab/relay.sh check
```

Each build replaces the private files under `$CORAL_LAB/artifacts/relay`. The kernel build uses Google's [4.14 Pixel source at 6ef2550](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/), a [configuration delta](../relay/floral.patch) and a [devfreq cleanup fix](../relay/devfreq.patch). The latter leaves final object destruction to the release callback. The build omits UFS, MMC, modules and USB storage. An independent clean build produced the same kernel configuration as run 47. Build identifiers can change the binary hash.

The [Linux display diagnostic](../relay/panel.c) checks the live Coral panel and the reserved firmware buffer before drawing. No Linux display driver claims the two MDP ports. The relay keeps the firmware display clocks, supplies and bus bandwidth until handoff. Without the bandwidth request the screen stopped updating around late initialization.

The default relay build checks the package and its contents on the host. Only an explicit `CORAL_RELAY_VM=1 bash lab/relay.sh check` runs the two Cortex-A76 Linux fixtures. A test init checks USB framing over a socket pair, verifies a known SHA-256 digest, rejects a one-byte change and passes the FDT to a small arm64 test through kexec. The production init must reject the virtual board before it can open USB. The VM does not emulate the physical cable or Qualcomm display bus. Only a live run demonstrates the entire path.

Logs, user-supplied restore data, compiled images and camera originals stay in the private lab. The gallery contains cropped phone photographs and QEMU frames.

## Check a separately delivered RAM disk

After building the [arm64e utility test](userspace.md#run-the-arm64e-child-test), use the following sequence for the resident disk profile. Run from the repository with `CORAL_LAB` set as in the lab setup.

```sh
dir="$CORAL_LAB/private/apple/24B156/test"
python3 -B tools/ios_sparse.py "$dir/system.apfs" "$dir/vmstat-ram-stage.apfs" \
    "$CORAL_LAB/artifacts/resident.img" "$dir/vmstat-8.trace" --resident
bash lab/arm64.sh vresident
python3 -B tools/boot_xnu.py --system --cpus 8 --resident --vmstat
bash lab/arm64.sh resident
bash lab/verify.sh resident
bash lab/relay.sh usb-disk
bash lab/phone-vm.sh resident --vmstat
```

The example uses only the utility trace. Run 48 also supplied a prefix of the larger A76 startup trace as a second trace argument. Traces must come from the same three containers in the same order. Disk size depends on the blocks read. The host accepts at most 1,792 MiB in the resident profile. This is a build budget. Only the measured sizes in the hardware log are confirmed.

The XNUP entry contains the expected address, length, SHA-256, first APFS block and sparse header. The Linux build checks that the descriptor matches the selected disk. Its USB receiver checks the length and digest again before kexec. The Coral shim rejects an overlap with the kernel, a missing APFS header or mismatched placement before writing the upper bank. The disk stays in place. A direct boot of the second stage alone has no disk to use.

### Packed resident blocks

The optional `--resident --lz4` format uses the host's liblz4 and XNU's raw LZ4 decoder. The four MiB stage stays intact. Each table entry identifies one of the original 4 KiB blocks across the three containers. A zero entry always means a missing block and the driver returns an I/O error. Each nonzero entry is a one-based byte offset into the packed data.

For more room, use `--resident --lz4-hc` in place of `--resident --lz4`. The host spends more time finding matches within each page using LZ4 HC level 7. The disk format and the XNU decoder stay the same. Both encoders store a page verbatim when compression would save no space.

The `CORALSPARSE2` header adds the packed data length after the original table and data offsets. Each record starts with a two-byte little-endian length. A length of 4,096 identifies a raw page. Smaller records must expand to exactly 4,096 bytes. The host reads every record back and compares it with the source before replacing the private disk. The driver decodes full pages directly into the read buffer. Short reads use a shared scratch page under a lock. No expanded copy of the entire disk is required.

Add `--grouped` to either packed mode to use `CORALSPARSE3`. The stage and logical block numbers stay the same. An aligned group of 16 present pages can share one compressed record that expands to 64 KiB. The upper bit of each of its 16 entries marks the group. The low 31 bits store the one-based byte offset. A group with a hole or an incompressible payload falls back to independent page records. A previous grouped disk passed through `--base` keeps the format.

Use `--deflate-groups` for `CORALSPARSE4`. A complete group uses one zlib stream. Single pages still use the LZ4 or raw V2 record format. The kernel uses the same libdeflate decoder as the APFS driver. It allocates the decoder once at disk registration, with access serialized under the cache lock. A short output, a failed checksum or trailing bytes fail the read. A V4 base keeps its format automatically. Converting a V3 base checks the original group against the source before replacing it.

Use `--resident --lz4-hc --zstd-groups` for `CORALSPARSE5` with the timed startup kernel. The host uses libzstd at level 19 with a content checksum for each complete group. The standalone [decoder](../drivers/coral_zstd.h) checks the frame header, compressed extent, 64 KiB content size and checksum. Each group is a single segment without a dictionary. Isolated pages and incompressible groups use the same independent records as V2. The reader shares one 128 KiB static workspace between four cache slots.

The [startup build](../lab/zstd-reader.sh) generates the decoder from a fixed upstream revision outside the checkout. The script verifies the upstream commit and generated source digest. Startup verification runs the [decoder tests](../tests/zstd.c) with the same generated source. To convert an older disk, pass it via `--base` and select `--zstd-groups`. The packer checks old groups against the source during conversion and reads back every page before accepting the result. A subsequent build using a V5 base retains its format.

For an existing V4 or V5 base, `--fill-smaller-groups` checks partial groups against the full input disk. It only adds the missing pages if compressing all 16 together costs fewer bytes than the base records already occupy. It skips empty groups, groups containing a container header and the short group at the end of a disk. The assembler still verifies every selected page against the input and keeps every previously covered offset. Separate optional additions can consume the savings. The index and kernel formats stay unchanged.

The [kernel reader](../drivers/coral_packed.h) checks every group member before decoding. It uses four fixed buffers under the packed-disk lock and can serve short reads from a validated group. A failed decode invalidates its cache slot. Both the loader and the relay need to recognize the new header. Rebuild the kernel, both second stages and the relay before testing the new format.

For a timed startup build, substitute this example for the disk assembly step below. Adjust the ranges to the known reads of your own trace. Additional traces must refer to the same source image. Both emulated profiles and the relay must be rebuilt when the disk changes.

```sh
python3 -B tools/ios_sparse.py "$dir/system.apfs" "$dir/startup-stage.apfs" \
    "$CORAL_LAB/artifacts/startup.img" "$dir/startup-8.trace" \
    --resident --lz4 --margin 32 \
    --include-range 2822943 4097 --include-range 3733403 8193 \
    --include-range 3771904 4096 --include-range 1977750 4097
```

## Timed launchd trial

The `startup` profile runs Apple's original `/sbin/launchd` after checking all three read-only mounts and the 15-file inventory. Use the prepared 24B156 lab, the [A76 full-disk guest](userspace.md#reproduce-on-the-mac) and the Linux kernel above. The steps below replace private test builds only.

```sh
dir="$CORAL_LAB/private/apple/24B156/test"
bash lab/ios-vm.sh boot 24B156 8
bash lab/ios-stage.sh startup 24B156 8
python3 -B tools/ios_sparse.py "$dir/system.apfs" "$dir/startup-stage.apfs" \
    "$CORAL_LAB/artifacts/startup.img" "$dir/startup-8.trace" --resident --margin 4
bash lab/ramkernel.sh startup
bash lab/arm64.sh vstartup
bash lab/startup-vm.sh serial
bash lab/arm64.sh startup
bash lab/verify.sh startup
bash lab/relay.sh usb-startup
bash lab/startup-vm.sh pixel
```

The first command records block reads from the complete disk. The `--margin` option also takes four adjacent blocks on each side of each run of reads. Startup order and file read-ahead vary across boots. A trace describes one execution and cannot guarantee coverage. Missing blocks remain I/O errors. Supply additional traces of the same source containers or `--include-range FIRST COUNT` when a new run needs more blocks. Regenerate both second stages and the relay after changing the disk.

The loader reads five names from the local restore for Darwin's target and product queries. It keeps the Pixel's own memory, timing, CPU topology and display geometry. No unit serial numbers are imported. The stage creates its writable directories in RAM. With no Linux process left after kexec, XNU arms a 420-second PSCI reset before PID 1 starts. The panic return path also requests a reset. Neither protects against a completely stalled kernel. Keep this separate from the file-test profile, whose original PID 1 remains responsible for shutdown.

The serial fixture requires the timer, boot profile, volume matches, launchd banner and timed return. The SMC fixture checks placement conflicts, memory guards and reset time. At 65 seconds both fixtures read the displayed glyphs for 15 file matches, the launchd banner and zero missing reads.

For a diagnostic run, `bash lab/startup-vm.sh pixel-reset` pauses QEMU at the guest reset. It checks the guards again and reads the final framebuffer for the `TIMED RESET` label and zero missing reads. This test expects the startup console to remain on screen. Use `pixel` for runs where the compositor may already have presented an image.

### Reading the startup console

Only a timed Coral boot with the sparse disk starts the [diagnostic display](../drivers/coral_startup.h). The first four rows report messages seen in the console log. A dash means that the observer has no evidence for that step yet. In particular, the test program announcing its intent to start launchd leaves the launchd row blank until the Darwin Bootstrapper banner arrives.

The next rows show current process IDs for SpringBoard (`SB`) and backboardd (`BB`) and the number of processes sampled. Elapsed time starts at driver initialization. The APFS counter includes repeat requests. Below it the driver records up to six distinct missing block numbers in order, left to right. With seven or more distinct misses, the four early boot rows give way to a grid. Its 30 rows store two block numbers each. The lower six numeric labels stay visible so the reader can check the orientation. A full grid may omit further reads.

From run 64 onward, the final report expands to 60 rows when more than 60 distinct pages are missing. For the taller grid pass `--slots 120` to the reader. The reset reason moves above the grid and the compact counters below it show the two PIDs, elapsed seconds (`T`), presentations (`SW`), watchdog beats (`WD`) and total failed reads (`M`). A full grid of either size is a lower bound.

An optional `BB` or `SB` followed by a page number immediately above the grid identifies the first omitted page requested directly in that process context. The driver cannot attribute a read completed on a kernel worker to a particular application. A missing page alone cannot establish the cause of a service exit.

For an upright private photo, measure the four outer corners of the white grid clockwise from the top left. Pass those eight coordinates, the dimensions in pixels and the six printed numbers to [the reader](../tools/miss_grid.py). It reads one frame of 8-bit grayscale pixels on standard input. The example assumes a corrected photo and a shell array for each set of values.

```bash
ffmpeg -v error -i "$photo" -frames:v 1 -pix_fmt gray -f rawvideo - |
    python3 -B tools/miss_grid.py "$width" "$height" \
        --corners "${corners[@]}" --visible "${visible[@]}"
```

Check the detected IDs against the disk index before using them. The reader rejects a broken border, a failed slot check or a mismatch with the six printed numbers. Keep the photo private.

After [run 56](hardware.md#2026-12-27--run-56--watchdogd-exit), the startup screen also shows `WD BEATS`. Each increment is a heartbeat accepted from the watchdog client. Zero can mean the client has yet to open or has opened without checking in. A registration message alone cannot establish that the daemon is working.

The line under early boot can identify a launchd shutdown or a reported critical job crash. On kernel exit, `TIMED RESET` identifies the scheduled reset. A panic marker in the bounded text can identify a failure. After run 93 the watchdog can also identify its own panic independently. `PANIC NO HEADER` indicates an active panic without a recognizable header. `XNU RETURN` means the kernel took the early return path without a recognized panic or launchd shutdown message. See the [UFS return trace](dsu.md#reading-a-return-after-the-bar). An abrupt reset may leave no indicator. The startup timer now allows six seconds for the final report before the PSCI reset. On the early return path, [the kernel](../patches/0022-startup-report-time.patch) leaves a successfully drawn report visible for 20 seconds. It retains an eight-second delay if it cannot safely draw the report. This interval starts after the trial has ended. The startup and service deadlines are unchanged.

On a panic, look below the missing blocks for a source filename and line number. For example, `RECOUNT.C 585` means that XNU named line 585 of `recount.c`. When the location is missing, `SITE` can give the ARM64 instruction index of the call from the start of the matching kernel text. Use the unstripped symbols from the same build. The optional `TASK PID` and short executable name identify the task current at the panic. Its presence alone does not establish what caused the panic. The panel omits paths, live addresses and free-form log text.

When the first IOSurface reaches the display driver, the console stops drawing. The kernel continues to sample process IDs in memory every two seconds. At the end of the trial it closes the presenter to new frames. If a writer still owns the panel, XNU skips the report and proceeds with the reset.

On an idle panel, `XNU END REPORT` shows the last sample time and PIDs, the number of completed presenter calls after handoff (`SWAPS`), accepted watchdog heartbeats and missing reads. A swap count alone cannot establish that the contents changed or that the home screen works. Verify the corresponding screen separately.

Through run 61 the grid could obscure the service exits. The new report puts them above the title. Each entry shows the first observed exit with a signal and a reason, formatted as `PID/signal/reason namespace`. For example, `BB 65/9/20` means backboardd PID 65 received SIGKILL with watchdog as the reason. The other tags are `SB` for SpringBoard, `RB` for runningboardd, `WD` for watchdogd, `LG` for logd and `TM` for thermalmonitord. A blank field means this diagnostic recorded no matching exit. The job named by launchd in a critical crash report can differ from the task that requested the panic.

### Watchdog service for timed boots

The 24B156 job for `watchdogd` names the `IOWatchdog` provider. An earlier A76 guest reported a trap in the daemon while looking for this service. In run 56, XNU on the Pixel panicked during a critical exit with `watchdogd` as the current process. The [software watchdog](../drivers/coral_watchdog.h) registers the service for the two timed Coral profiles and keeps boot-stage reports in memory. Opening the client and submitting a heartbeat require administrator privilege and the watchdog entitlement.

| Profile | First check-in deadline | Interval after a heartbeat | Independent reset |
| --- | ---: | ---: | ---: |
| [Pixel UFS startup](dsu.md#supervised-startup) | 3,600 s | 45 s | Off |
| Pixel legacy relay startup | 420 s | 45 s | 420 s |
| Serial and Pixel startup fixtures | 3,600 s | 45 s | Off |
| Full read-through A76 guest | 1,800 s | 300 s | 5,400 s |

In run 60 the slower A76 fixture had reached cache delivery at the original 180-second first check-in deadline. It panicked before the extended 240-second trial could reach its timer. From run 61 onward the first deadline matches the duration of the phone test. Run 62 reached the four-minute reset with both service IDs. The current seven-minute trial keeps the 45-second interval after the first heartbeat. Once the independent reset starts, the software watchdog stops expecting check-ins during the six-second report. A report from the daemon about an expired service still triggers a panic.

Only a valid daemon check-in renews the software watchdog. Disconnecting leaves it armed. On expiry, XNU takes its panic path. The separate startup timer remains fixed. Both timers depend on a functioning kernel scheduler. Neither uses the Qualcomm hardware watchdog.

An independent full-disk Cortex-A76 guest opened the watchdog client and logged its first heartbeat after 1,164 seconds of host time. The Pixel recorded three check-ins by 144 seconds of its startup trial.

The driver distinguishes missed heartbeats (`PANIC WD TIMEOUT`) from a service failure reported by the daemon (`PANIC WD SERVICE`). A known name in the first failure clause can narrow that second label. An unknown name stays private. The daemon's deadline and response are unchanged.

Before the first swap, a title like `BB 65 SIG 9 NS 20` reports a signalled exit from the loader log. The fields are the service, PID, signal and XNU reason namespace. The observer keeps the first report for each of backboardd, SpringBoard, runningboardd and watchdogd, in that display priority order. Exits without a signal and reason may have no record.

### Reading the thermal report

The [loader](../loader/layout.c) verifies both TSENS nodes against Google's [SM8150 device tree](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/qcom/sm8150.dtsi#3515). A physical boot CPU with the Qualcomm part number observed on Coral is also required. The QEMU fixture copies the phone's device tree, so the tree by itself cannot distinguish the two. The loader adds `coral_tsens=1` only when those checks pass in the native startup or [UFS diagnostic](storage.md#native-xnu-reads--run-77) profile.

A dedicated [sensor thread](../drivers/coral_startup.h) maps the measurement windows read-only and polls once per second. It runs independently of the console, the disk type and the restart timer. The optional battery gauge runs every other sample. The read-only `kern.hakios.coral_tsens` value contains four 16-bit fields from high to low, the sample sequence, valid count, peak and latest maximum. Temperatures are signed tenths of a degree. Sequence numbers wrap. A count of zero means there is no current reading.

The [Mi 9 sampler](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/drivers/board/thermal.c) also supports a one-second observation mode. Its [job builder](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/userland/userland/mkjobs.py#L218-L220) filters thermalmonitord and watchdog jobs by default. Coral keeps the existing iOS jobs. Reading SoC temperatures alone does not supply all the sensors expected by the iPhone profile.

The sampler reads 16 inputs on the first controller and 12 on the second. The [status register](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/thermal/tsens2xxx.c#299) contains a validity bit and a signed reading in tenths of a degree Celsius. The upstream decoder rejects invalid and implausible readings. `TSENS` gives the number of valid inputs. `NOW` and `MAX` give the hottest reading in the last sample and the highest reading observed so far. The panic handler uses a stored sample. It never touches the hardware.

These readings describe the SoC. Battery temperature comes from a separate gauge. This diagnostic does not set clock rates, modify trip points or publish substitute readings to thermalmonitord.

If watchdogd supplies a missing-sensor list, the bottom row shows up to five recognized names in capitals. A plus sign means more names or an unrecognized token. `MISS-` means the field was empty. A blank row means no field was captured. The parser keeps a bitset and discards the message. The name of the expired service still comes from the first failure. A separate `TM` page number above the grid records the first missing read in thermalmonitord's direct context.

### Pixel battery gauge

The [direct UFS startup](dsu.md#supervised-startup) can inherit pin setting 7 on the gauge bus. In Google's [SM8150 pin map](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/pinctrl/qcom/pinctrl-sm8150.c#1736), GPIO98 and GPIO99 select QUP7 with function 1 at bit 2. [Pull-up](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/pinctrl/qcom/pinctrl-msm.c#282) contributes the low two bits. The driver preserves the inherited mux and bias, requires both lines high and checks the clock, FIFO and sequencer state. The tests reject the other 1,020 settings outside the four reviewed values.

The relay can leave the SE7 clock enabled. In that case XNU checks the branch state without writing to the clock vote register. If XNU requests the clock, it releases only its own vote. The sampler declines to use an engine with an active command, queued bytes or enabled GSI events.

The [Pixel 4 XL battery tree](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/google/sm8150-coral-battery.dtsi#18) puts the Maxim gauge on serial engine 7. Android on this test phone identifies the same device on I²C bus 2. The [loader](../loader/layout.c) checks both pin groups, the controller and clock IDs, the device address and the gauge's compatibility flags. The Cortex-A76 guest never gets the `coral_gauge=1` argument.

The [sampler](../drivers/coral_gauge.h) checks the pins, clock votes and engine before a transaction. It uses Google's [400 kHz timing](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/i2c/busses/i2c-qcom-geni.c#183) and the common HakiOS polled FIFO code. Clock and pin changes are temporary. Each request sends a single register index to `0x36` and asks for two bytes with a repeated start. The driver rejects short responses, including a partial FIFO word. It never selects the NVRAM address or writes gauge or charger settings.

The device name selects the [MAX1720x](https://www.analog.com/media/en/technical-documentation/user-guides/max1720xmax1721x-software-implementation-guide.pdf#page=2) or [MAX1730x](https://www.analog.com/media/en/technical-documentation/user-guides/max1730xmax1731x-software-implementation-guide.pdf#page=4) register map. A successful sample requires a recognized part and plausible temperature, voltage and charge values with a battery present and no reset flag. The [power source](../drivers/coral_gauge_service.h) publishes only these measured properties and the normalized capacity scale. It makes no claim about the external power source or charging state. A failed sample is [repeated once](cpu-thermal.md#failed-readings). A second failure removes the service until a later sample succeeds. An implausible temperature or a failed pin or clock restore stops further requests.

On the console `BAT` is battery temperature in tenths of a degree Celsius, `MV` is cell voltage in millivolts and `N` is the count of published samples. `BAT ERR` refers to the code in `enum coral_gauge_code`, with `D` for detail. Error 17 means registration or update failed. On a thermal watchdog panic the `ID` row gives the bitset from [coral_sensor_ids](../drivers/coral_heartbeat.h), starting at bit 0. Bit 63 records a list field and bit 62 an unknown token. A bit records a name supplied by the watchdog. It does not describe any physical wiring.

The gauge reads the integer byte of RepSOC, as in the [Pixel gauge driver](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/power/supply/max1720x_battery.c#989). A fractional byte at 100% is valid. A charge above 100 in the integer byte is still an error. For range error 15, `D` gives the register number in decimal. It shows 6 for charge, 8 or 27 for temperature and 9 or 26 for voltage.

### Checking first-start services

The [Mi 9 comparison](comparison.md#data-migration-on-first-start) explains the version files on the fresh RAM volume. The serial checkpoint `CORAL STAGE fresh var version ready` precedes the volume tests and launchd. It confirms successful file creation. It cannot show whether an iOS client read the preferences.

The final Pixel report shows three small fields next to the task PID. `DM` tracks com.apple.datamigrator, `SU` tracks Setup and `PB` tracks PreBoard. A 0 means absent in every completed sample, 1 means seen previously and 2 means present in the last sample. These are snapshots every two seconds. A process can start and exit between samples. A running process alone cannot establish progress through migration or Setup.

### Polled temperature devices

The [Google SM8150 thermal map](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/qcom/sm8150-thermal.dtsi#922) assigns a cooling CPU to each TSENS0 input. The [sampler](../drivers/coral_hid_temp.h) requires every input in a group before computing an average or maximum. The names in the second column are the lookup strings used by this restore. The grouping is specific to Coral.

| Mask bits | Product | Real source |
| --- | --- | --- |
| 0, 1 | Average and maximum for pACC group 0 | CPU 4–6, inputs 7–9 and 11–13 |
| 2, 3 | Average and maximum for pACC group 1 | CPU 7, inputs 10 and 14 |
| 4, 5 | Average and maximum for eACC group 0 | CPU 0–3, inputs 1–4 |
| 6 | TG0B | Live single-cell gauge temperature |
| 7 | Average for GPU MTR group 2 | TSENS0 input 15, gpuss-0 |
| 8 | Maximum for GPU MTR group 2 | Hottest of gpuss-0 and gpuss-1 |
| 9 | Average for GPU MTR group 3 | TSENS1 input 11, gpuss-1 |
| 10, 11 | Average and maximum for ANE MTR group 0 | TSENS1 input 8, Qualcomm NPU |

The [SM8150 thermal zones](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/qcom/sm8150-thermal.dtsi#329) supply two GPU probes and [one NPU probe](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/qcom/sm8150-thermal.dtsi#464). Each single-probe zone has a spatial average equal to the current measurement. The NPU maximum is the same measurement. The GPU maximum follows [Google's gpuss-max-step](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/thermal/qcom/qti_virtual_sensor.c#107) and requires both inputs to be valid. No clocks, throttling settings or temperature limits change. These are Coral's physical zones. The iOS product names describe their role in the interface and do not establish equivalent silicon or thermal limits.

The [IOKit service](../drivers/coral_temp_service.h) implements a polled subset of [IOHIDEventService](https://github.com/apple-oss-distributions/IOHIDFamily/blob/777ccd9698845aadf711e32d843c8c9b777431d9/IOHIDFamily/Info-IOHIDFamily-Embedded.plist#L53-L75). It uses the [service client entitlement](https://github.com/apple-oss-distributions/IOHIDFamily/blob/777ccd9698845aadf711e32d843c8c9b777431d9/IOHIDFamily/IOHIDEventServiceUserClient.cpp#L225-L244). No writable hardware link or event queue is exposed. An invalidated sample or a sample at least five seconds old is unavailable. A [temperature event](https://github.com/apple-oss-distributions/IOHIDFamily/blob/777ccd9698845aadf711e32d843c8c9b777431d9/IOHIDFamily/IOHIDEvent.cpp#L632-L649) carries a signed 16.16 value in degrees Celsius. The [optional Mac test](../tests/hid_temperature.m) serialized 19,001 synthetic values from −40 through 150 °C at 0.01 °C intervals. The Mac HID framework returned each event byte for byte. Each decoded temperature differed from the input by less than 1/65,536 °C. This tests the encoder locally. It sends no event to a device and cannot confirm an iOS daemon's health.

Runs 69–71 used three decimal masks on the `H` line. Starting with run 72, `HX` gives the three masks in hexadecimal. Each has 16 bits. A value of `0FFF` sets all 12 defined bits. From left to right they record registration, a completed open and a successful event copy. A bit remains set for the rest of that boot. A successful copy shows that an authorized client obtained a reading. It cannot identify which subsequent consumer used it. The iOS watchdog report is independent.

### Fresh data volume template

The `startup` and `vtrace` builds need the mounted 24B156 restore and the matching three-container `test/system.apfs`. The [stage script](../lab/ios-stage.sh) builds the pinned HakiOS APFS host tool with OpenSSL and invokes only its read-only census and file reads. A Mac mounting an image with ownership disabled can show a single local UID and group for all entries. The [template generator](../tools/var_template.py) takes numeric owners and groups from the APFS inodes, verifies modes and data against the mount, and rejects malformed paths, unexpected links and executable files.

The generator excludes the staged system apps and the contents of MobileAsset. It keeps the empty MobileAsset directory. The ten regular files total 45,106 bytes. The template includes the local directory-service data and global preferences from this restore. The original localtime link is checked before the stage creates the timezone links. The stage, generated include file and disk contain private firmware data. Keep them in the private lab.

The [Mi 9 volume builder](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/darwin/tools/mkvarskel.py#L23-L39) supplements the restore with 15 service directories. On 24B156 the restore supplies four of them. Run 75 keeps those four unchanged and adds the other 11 after verifying the original 117 directories. They are empty at creation.

| Paths relative to `/private/var` | Owner and group | Mode |
| --- | --- | --- |
| `db/uuidtext`, `db/diagnostics/timesync` | 272, 272 (logd) | 0755 |
| `containers` and its `Data`, `Shared` and `Bundle` subdirectories | 0, 0 | 0755 |
| `mobile/Containers` and its `Data` and `Shared` subdirectories | 501, 501 | 0755 |
| `root/Library/Caches`, `root/Library/Logs` | 0, 0 | 0700 |

PID 1 creates the template only after mounting a fresh RAM file system. It applies directory modes and ownership in parent-first order and creates files exclusively. A failed operation stops before launchd. `CORAL STAGE data template ready` marks completion. The template does not import user data from an earlier run or touch Android storage.

### Shared cache coverage

Launchd starts the executable in the SpringBoard app. Checking that file alone misses code in the separate SpringBoard framework. We compared the run 70 index against 101 selected images in the shared cache, including SpringBoard, backboardd support libraries, Home, Setup, PosterBoard, input and graphics. We matched the [dyld image records and mappings](https://github.com/apple-oss-distributions/dyld/blob/main/include/mach-o/dyld_cache_format.h) to Mach-O segment ranges, then resolved the file extents in the read-only OS container. The link-edit subcache is compressed in a resource fork. A request can cover more than one library, and a 4 KiB disk page can intersect two 64 KiB compression chunks.

Seven of those images had gaps in their `__TEXT` segments. The 1,300 pages listed here apply to this specific three-container 24B156 lab layout. Each range gives the first 4 KiB page and a count, as accepted by `--include-range` in [ios_sparse.py](../tools/ios_sparse.py).

| Image | Ranges missing from run 70 |
| --- | --- |
| SpringBoardHome | 2679051 + 112 |
| PosterBoardUIServices | 2711847 + 20 |
| GameController | 2771227 + 168 |
| PosterBoard | 3027887 + 548 |
| SpringBoard | 3043971 + 52, 3044895 + 72, 3045111 + 96, 3045611 + 44, 3045775 + 108 |
| SetupAssistantSupportUI | 3529987 + 28 |
| UniversalHID | 3593355 + 52 |

For example, `--include-range 2679051 112` adds the first interval. The ranges depend on the exact APFS layout. Use the mapping of your input image and retain its original page numbers. A clean check only establishes coverage of the selected ranges.

The [run 71](hardware.md#2026-12-27--run-71--framework-coverage) disk contained every page in the comparison above. In a separate Cortex-A76 experiment with the earlier run 68 kernel and stage, QEMU preloaded 276,005 pages and kept the original three APFS containers as a read-only backing device. It issued 1,555 reads for 1,499 distinct additional pages and no writes. All 277,504 preloaded or requested pages were present in the run 71 phone image.

In both the preloaded and cold guests the watchdog terminated the first backboardd. The preloaded guest recorded this at 1,240 seconds and the cold guest at 1,295 seconds. Each showed a different backboardd PID after the termination. The watchdog later reported an expired backboardd in both. This reproduced a display service failure with the full disk available. The phone's own final report is required to identify which service expired on hardware.

### Checking the Mi 9 service list

The [Mi 9 budget tool](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/darwin/tools/ram-budget/cache_images.py#L24-L31) lists 22 jobs. It estimates what to include in a RAM image. The [Mi 9 RAM builder](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/devices/cepheus/build-ram.sh#L26-L41) expects a separately prepared system. Its maximum of 3,392 MiB already exceeds the Pixel relay's 1,792 MiB budget.

For the Pixel comparison, resolve the 22 labels against the 24B156 launchd plists. Add xpcproxy and launchd. The two preference jobs share one binary, leaving 23 distinct executable paths. Resolve PlugInKitDaemon from the OS Cryptex. Walk the Mach-O load, weak, re-export and upward references, then map the segments and export tries to original APFS pages. This does not predict every dynamic load. A listed page might never be read, and an executable present in the disk might never run.

On run 74, all 22 job definitions were present. The remaining 67 executable pages belonged to wifid. Of 164 directly linked cache images, seven had gaps in their mapped code or exports. The table gives cumulative sizes computed with the V5 encoder, including the stage, index and alignment.

| Cumulative selection from run 74 | Extra pages | Disk MiB |
| --- | ---: | ---: |
| Run 74 | 0 | 1,588.67 |
| Complete the 23 executables and 164 directly linked images | 858 | 1,590.03 |
| Also cover mapped data and exports across the resolved library graph | 2,006 | 1,593.86 |
| Also follow the required links from backboardd, logd and runningboardd | 20,747 | 1,620.50 |
| Also follow those three services' optional links | 30,517 | 1,631.23 |
| Follow all resolved links from all 23 executables | 190,166 | 1,849.64 |

The run 75 candidate uses the 1,620.50 MiB selection and adds 212 pages of Spotlight settings. All 492 required cache images reachable from backboardd, 125 from logd and 131 from runningboardd passed the segment and export checks. Those sets overlap. The host verified all 1,076,710 retained pages and the standalone decoder repeated the comparison. The disk still reports an I/O error for an omitted page.

### Logging preferences at startup

We sampled the A76 guest to find out whether backboardd was drawing, waiting for input, or still in initialization. The guest exposed the full system disk and used the same fresh data template as the phone. Starting at 491 seconds, its only backboardd thread repeatedly appeared in a synchronous request for logging preferences. Apple's [Firehose client](https://github.com/apple-oss-distributions/libdispatch/blob/a641558f447659d90ad002ef0ee6f0212273fbfc/src/firehose/firehose_buffer.c#L584-L603) sends that request to the logd port. The [interface](https://github.com/apple-oss-distributions/libdispatch/blob/a641558f447659d90ad002ef0ee6f0212273fbfc/src/firehose/firehose.defs#L26-L63) defines the call. The trace alone cannot tell us whether logd is delayed on the Pixel.

For a [physical comparison](../patches/0020-logging-timing.patch), a timed Coral kernel records first observations of two message IDs in the relevant processes. We verified request 11603 and reply 11703 with Apple's MIG compiler against the lab's pinned libdispatch. A different system implementation could use other IDs. The [sampler](../drivers/coral_startup.h) keeps only whole seconds since the console started. It reads no message bodies. It changes no message, reply or timeout.

The physical console and the final report show `LB` for backboardd and `LS` for SpringBoard. In runs 73–75 the two values are the first successful send and the first subsequent matching reply ID received by that process name. Starting with run 76 a [third timestamp](../patches/0023-logging-send.patch) at the left records the first attempt, before the kernel waits for room in the destination queue. A long gap before a successful send differs from a long wait after it. A failed first attempt and a successful retry can also cause a gap. `LD` shows the first such request received by logd and its first subsequent reply with that ID, across clients. These fields do not correlate individual calls or validate their returned contents. Equal numbers denote the same second. A dash means unobserved. Recorded process exits have priority if the panel runs out of fields.

The single hex digit after `L` summarizes sightings of those two numeric IDs across all callers before process-name filtering. Bits 0 and 1 record a sent and received request. Bits 2 and 3 record a sent and received reply. The mask retains no destinations, names, message contents or return values. These are separate first observations and may involve unrelated clients.

### Service and panic fields

On a regular hardware exit, the third pair of exit fields and the [touch pin survey](touch.md#touch-pins-after-the-linux-relay) now occupy separate rows. The line below them shows a service's presence in the two-second snapshots. A 0 means never seen, 1 means present earlier and 2 means present in the most recent sample. The letters stand for runningboardd, accessoryd, logd, logd_helper, watchdogd, thermalmonitord, transparencyd and deleted, in order (`R A L H W T X D`). A task can be present while waiting for another service. A short-lived task can also fall between samples. Shutdown messages and the expanded page grid take priority over this line.

For a generic userspace panic from launchd, `U` gives the length of the first description line, capped at 512 bytes, then a hexadecimal keyword mask. The [list in the reader](../drivers/coral_boot_log.h) has one bit per term, starting with bit zero. The display retains no free-form text. A term in the line can provide a lead without identifying the cause of the panic.
