# Bring-up status

## 2026-12-30 UTC

iOS's Camera app takes photos and 1080p video with both rear cameras and the front one, both speakers play, and the flashlight works from the Lock Screen: [cameras and speakers](docs/camera-and-sound.md). Hitches of 35 ms and more fell from 235 to 84 in the same gestures, [measured against the version of the day before](docs/gallery.md#a-day-of-making-it-smoother--runs-266-to-269). Microphones, face unlock and everything that needs an Apple Account do not work.

## 2026-12-29 UTC

[Run 188](docs/gallery.md#ios-on-the-pixel--run-188) is where the port stood. iOS starts to the Lock Screen by itself, draws with Metal on the Adreno 640 and runs the panel at 60 or 90 Hz. Wi-Fi, Bluetooth discovery, GPS and the motion, light and compass sensors work with iOS's own services. Speakers, microphones and cameras did not work yet. The entries below are older.

[Run 109](docs/gallery.md#interactive-home-screen--run-109) reached the iOS 27.2.1 Lock Screen in about 50 seconds on the Pixel 4 XL. A manual swipe opened SpringBoard by 67 seconds. A second swipe changed pages. The phone reopened Data and used the temporary watchdog comparison. GPU initialization stopped at `GPU E5 COMMAND DB`, so the [Home Screen](docs/photos/springboard-109.jpg) used software rendering.

[Run 108](docs/gallery.md#first-queued-touchscreen-contact--run-108) reached the iOS swipe prompt in 4 min 36 s. **The touchscreen did not control the interface.** The driver queued a physical contact, but the owner saw no response to taps or swipes after the [release correction](docs/touch.md#last-finger-release). The side button woke the screen in run 107. The owner restarted the Pixel manually and ended testing.

[Run 107](docs/gallery.md#two-live-input-services--run-107) connected the Pixel FTM5 touchscreen and power and volume buttons to independent iOS event queues. The phone reported all three physical keys available. At 60.6 seconds both readers had opened their service, obtained a queue descriptor and registered for notifications. The [input row](docs/touch.md#live-input-row) reports event delivery separately. The Home indicator and information button appeared at 229.9 seconds. The owner confirmed the side button woke the display. The [swipe prompt](docs/gallery.md#side-button-wake--run-107) returned, but a manual swipe and an information-button tap produced no visible response.

[Run 106](docs/gallery.md#first-setup-controls--run-106) displayed the Home indicator and information button after 220.2 seconds using the temporary watchdog comparison. SpringBoard PID 34 survived both earlier kill times. Setup PID 314 was active. [Kernel interval measurements](docs/boot-performance.md#kernel-time-on-the-first-setup-screen) identified the software instruction path as the largest sampled contributor. The controls disappeared at 286.6 seconds. A tap did not visibly wake the screen. The physical key reader was inactive in this image. Android returned on slot A after a manual restart. No interactive Home Screen or automatic return was observed.

[Run 105](docs/gallery.md#inside-springboard-startup--run-105) confirmed an early LaunchServices database read-open on reused Data. No migration worker exit or bulk app scan was recorded. The saved first SpringBoard exit reported no successful check-ins. The final [call sites](docs/boot-performance.md#springboard-before-the-first-frame) showed UIKit laying out views. The phone panicked at 4 min 26 s with zero frames and returned to Android automatically.

[Runs 103 and 104](docs/gallery.md#springboard-on-reused-data--runs-103-and-104) both ended in a SpringBoard watchdog panic and an automatic Android return. The repeat used the same boot bytes and reopened Data, recorded no migration wrapper exits and produced zero presentations. SpringBoard missed its check-in even without the long visible migration. Neither the display completion handler nor a thermal service exit accounts for both runs.

[Run 103](docs/gallery.md#springboard-migration--runs-94-and-103) recorded two clean migration wrapper exits by 38 minutes and 3 seconds. The third wrapper opened the SpringBoard and MobileSafari migration bundles. The iOS startup bar was still visible.

[LaunchServices on run 103](docs/gallery.md#launchservices-database-writes--run-103) reached 264 app and 601 extension manifests. The observer recorded two successful database creates and replacements on Data. The first wrapper exited with no recorded failure. SystemAppMigrator and MobileSlideShow followed.

[Run 103](docs/gallery.md#apfs-writeback--runs-102-and-103) reopened the same APFS Data volume after a power-button restart. With the [writeback correction](docs/dsu.md#file-writeback), the first observation of 264 distinct app manifest opens came at 139.3 seconds. Cumulative Data writes at that point were 77 MiB compared with 1,690 MiB on the first boot.

[Run 102](docs/gallery.md#writable-apfs-data--run-102) verified a writable APFS Data mount on the Pixel's existing Android DSU allocation. The phone reached the iOS bar by 85.5 seconds. The [service trace](docs/hardware.md#2026-12-29--run-102--writable-apfs-data) showed the migration wrapper waiting while LaunchServices and MobileInstallation consumed CPU and opened System app manifests.

[Run 101](docs/hardware.md#2026-12-29--run-101--address-check-on-fresh-ram-data) verified the platform address properties. The same migration wrapper remained visible for 675 seconds before a manual restart.

## 2026-12-28 UTC

[Run 98](docs/gallery.md#launchservices-on-the-pixel--run-98) reached the startup bar by 79 seconds on the XNU clock. At 99 seconds the trace showed a LaunchServices migration wrapper, 34.58 °C skin, a 2,000 mA wired ceiling and 1,024 MiB cache. Android returned 148.42 seconds after fastboot acceptance. The reset cause is unknown. No lock or home screen was captured.

[Run 97](docs/gallery.md#wired-charger-readback--run-97) repeated the [storage comparison](docs/boot-performance.md#real-cache-and-lock-measurements) and read the wired charge limit. All eight passes across runs 96 and 97 matched the expected data. Average time in read calls fell 14.8%. Physical thermal trips and current reductions remain untested.

[Run 96](docs/gallery.md#physical-cache-replay-and-skin-temperature--run-96) verified the physical 1 GiB cache twice and the PM8150L skin sensor across 36 samples. The [standalone benchmark](docs/dsu.md#standalone-performance-check) returned to Android in 141 seconds. It never started Apple launchd.

[Run 95](docs/gallery.md#measuring-the-startup-wait--run-95) reached the startup bar by 81 seconds. At 161 seconds the Pixel had counted 12,022 repeat reads and measured disk lock contention. A migration worker had accumulated 0.3 seconds of CPU in 78 seconds. This was a short performance test. Android returned after a manual restart. The late watchdog failure remains open.

[Run 94](docs/gallery.md#springboard-watchdog-panic--run-94) identified **SpringBoard** as the overdue service. The Pixel reached the bar by 88 seconds and showed a [watchdog panic](docs/hardware.md#springboard-watchdog-panic-on-the-pixel) at a sample time of 5,454 seconds. Two SpringBoard processes received SIGKILL in the watchdog namespace. The Mi 9 display component registered three times and recorded no mode requests. One migration wrapper failed. Its relationship to the missed check-in remains unknown. Android returned automatically. No iOS lock or home screen was observed.

In [run 93](docs/gallery.md#live-migration-counters--run-93) the Pixel showed the iOS startup bar by 89 seconds. The same XNU binary as run 92 ran with Setup Complete and no saved data version or previous migration result. [The last two bar samples](docs/gallery.md#after-the-bar-stopped-moving--run-93) show migration activity behind a stationary bar. SpringBoard changed PIDs before [XNU returned](docs/hardware.md#the-last-two-bar-samples-and-return-to-android) at about 91 minutes. Android reported `watchdog`. No lock or home screen was observed. The cause of the return is unresolved.

[Run 92](docs/gallery.md#vnode-capacity--runs-91-and-92) confirmed the new vnode target on the physical Pixel. At 21 watchdog beats the phone had allocated 10,968 vnodes. The original Data Migrator process was still active with zero exits, compared with five exits in run 91. Android reported a watchdog reset after about 56 minutes. No startup bar was observed.

[Run 91](docs/gallery.md#first-data-migrator-exit--run-91) identified Jetsam as the source of the first Data Migrator termination with the Mi 9 migration record. The first image with this trace reported only the reason namespace. It did not determine which resource or policy triggered the exit.

At 100 seconds, [runs 89 and 90](docs/gallery.md#ufs-verification--runs-89-and-90) each showed 79 processes on the Pixel. Run 90 confirmed the platform UUID and Arm digest path. [Disk lock time per verified group](docs/hardware.md#2026-12-28--run-90--arm-verification-and-platform-uuid) fell from 1.61 to 0.64 ms.

Run 90 still showed diagnostics at 336 seconds. Data Migrator's exit count rose from three to seven in 28 console seconds, with SIGKILL as the latest status in both samples. Run 90 did not record the reason.

[Run 89](docs/gallery.md#fresh-ufs-startup--run-89) returned to the iOS startup bar with active CPU control and UFS depth 31. The first frame appeared at about 186 seconds on the startup clock. The bar was still advancing after 65 minutes when the operator ended the trial. Data Migrator can animate the bar using elapsed time. The [performance comparison](docs/comparison.md#what-the-clocks-measure) separates this first frame from other ports' lock screen times.

[Run 88](docs/gallery.md#active-thermal-control--run-88) showed SpringBoard and backboardd by 36 seconds. Each CPU group reached its highest ordinary Android frequency before the thermal policy reduced requests. The two phone photographs show early startup and the same services under sustained load.

[Runs 86 and 87](docs/gallery.md#faster-startup-on-ufs--runs-86-and-87) compared two physical starts of iOS 27.2.1 with the same fresh data profile. Both UI processes were visible by 52 seconds with clock control and queued reads. They were still absent at 76 seconds with the inherited clocks and one slot. The [queue comparison](docs/dsu.md#performance-profile) verified all 31 read slots. No lock or home screen has been confirmed.

[Run 83](docs/gallery.md#supervised-ufs-startup--run-83) continued displaying the iOS startup bar beyond ten minutes on the Pixel 4 XL with the watchdog active. The [Setup preference](docs/dsu.md#applications-and-setup) was present and 50 application paths were readable. [Run 82](docs/hardware.md#2026-12-28--run-82--pixel-thermal-inputs-and-setup-preferences) confirmed successful reads of all 26 temperature products before a thermal service abort. We have yet to verify a lock screen, Home screen or manual gesture in iOS.

[Run 81](docs/gallery.md#springboard-and-backboardd-from-ufs--run-81) verified the original job list on the phone and confirmed cache delivery, Apple launchd early boot and both UI processes on the full [UFS system image](docs/dsu.md). The phone then displayed the iOS startup bar. The [369-second sample](docs/hardware.md#2026-12-28--run-81--verified-job-list-and-ui-processes) showed 439 presentations and no UFS error. The watchdog reported an expired thermal service and 31 missing sensor names. Android returned to slot A automatically. A working home screen and touch interaction in iOS remain unverified.

[Run 79](docs/gallery.md#ios-volumes-on-ufs--run-79) mounted the three iOS 27.2.1 volumes from an [Android-managed image](docs/dsu.md) on the Pixel's internal storage. XNU verified the data it read and the diagnostic matched all 15 reference files. Stock Android returned on slot A with DSU disabled after 70.68 seconds. The full system image stays on the phone between boots.

[Runs 77 and 78](docs/storage.md#native-xnu-reads--run-77) verified repeated reads of both partition tables in XNU. All 28 SoC temperature readings updated independently of the startup timer in run 77. The original GPT has 15 occupied slots and no free entry.

## 2026-12-27 UTC

[Run 35](docs/gallery.md#updated-ram-boot-profile--run-35) confirmed the updated RAM boot profile on the phone. [Run 36](docs/gallery.md#running-apples-vm_stat--run-36) started the iOS 27.2.1 arm64e vm_stat child on the Pixel and observed its output and status 0. Android returned to slot A after 90.68 seconds.

On iOS 27.2.1 (24B156), the eight-core Cortex-A76 VM completed launchd early boot and displayed the Apple startup logo. The serial log records a SpringBoard process and a backboardd framebuffer swap. An interactive home screen remains unverified.

[Run 46](docs/hardware.md#2026-12-27--run-46--linux-to-xnu-in-ram) confirmed the Linux-to-XNU handoff on the Pixel. The image carried its own payload. It preserved firmware scanout and reproduced the 15-file read test. Android restarted on slot A after 94.29 seconds. [Run 47](docs/hardware.md#2026-12-27--run-47--second-stage-over-usb) reproduced that result with a separate USB transfer. [Run 48](docs/gallery.md#ram-disk-above-the-bootloader-limit--run-48) passed the arm64e utility test using a 347 MiB RAM disk delivered over USB.

[Run 49](docs/hardware.md#2026-12-27--run-49--timed-startup) brought a 1.56 GiB disk into RAM over USB. The Pixel reached a scrolling console and returned to Android. The serial A76 fixture with that disk recorded Apple's launchd completing early boot. The camera did not resolve that line on the Pixel.

[Run 50](docs/hardware.md#2026-12-27--run-50--apple-launchd-on-the-pixel) confirmed launchd early boot on the physical Pixel using the same RAM disk. The [startup console](docs/relay.md#reading-the-startup-console) briefly showed SpringBoard PID 31 and backboardd PID 65. The disk missed 27 reads starting at OS Cryptex block 3,737,499. Both process IDs disappeared and no graphical screen was observed. Android returned to slot A.

In [run 51](docs/hardware.md#2026-12-27--run-51--wider-apfs-coverage) Linux was still loading the larger disk after five minutes. The handset needed a manual restart. [Run 52](docs/hardware.md#2026-12-27--run-52--packed-ram-disk) put 607,452 source blocks into a smaller disk with per-block LZ4 compression. At 112 seconds SpringBoard and backboardd were still running with no missing reads. Later the phone reported new missing reads and a new backboardd PID, then restarted early. The first missing block was 3,157,391.

[Run 53](docs/hardware.md#2026-12-27--run-53--startup-diagnostics) kept both process IDs through the last sample at 136 seconds. The phone reported four missing blocks followed by an XNU panic. The restart happened before the timer expired. Android recovered automatically on slot A.

[Run 54](docs/hardware.md#2026-12-27--run-54--lz4-hc-and-panic-location) supplied every block missing from run 53. The phone showed zero missing reads at 134 seconds. The final sample at 138 seconds showed eight missing reads at new locations. XNU reported a panic with task PID 143. The link between the errors and the panic remains unresolved.

[Run 55](docs/hardware.md#2026-12-27--run-55--measuring-the-startup-disk) replaced the margins around the VM traces with the files behind earlier misses. The Pixel reported a SpringBoard crash at 82 seconds. All six block numbers on screen had been covered by run 54. A longer A76 test with the run 54 disk presented a 1440 × 3040 startup bar. The Pixel first displayed it in [run 59](docs/gallery.md#ios-startup-bar--run-59).

[Run 56](docs/hardware.md#2026-12-27--run-56--watchdogd-exit) restored all run 54 pages and added 1,371 more. The last Pixel sample showed zero misses with both service IDs present. The panic site resolved to XNU's critical process exit handler with `watchdogd` current. Android recovered on slot A.

[Run 57](docs/hardware.md#2026-12-27--run-57--software-watchdog) stalled at the XNU handoff and required a manual restart. [Run 58](docs/hardware.md#2026-12-27--run-58--watchdog-trial-at-1585-mib) kept the same kernel and all measured reads in a smaller disk. The Pixel registered three watchdog check-ins and still showed SpringBoard PID 31 and backboardd PID 65 at 144 seconds. The console recorded 29 failed reads. Android returned automatically before the startup deadline. We did not capture the final XNU message.

[Run 59](docs/hardware.md#2026-12-27--run-59--covering-the-later-a76-reads) reached the [first iOS startup frame on the Pixel](docs/gallery.md#ios-startup-bar--run-59). The phone showed a bar on black for at least 39 seconds. The last pre-frame sample showed three watchdog check-ins, zero failed reads and both service IDs. Android returned to the original slot automatically. The test did not establish home screen access or touch input in iOS.

[Run 60](docs/hardware.md#2026-12-27--run-60--following-the-first-swap) repeated the startup bar and recorded seven completed presenter calls. At 233 seconds both process IDs were absent. The watchdog timed out after 11 check-ins. The last report counted 161 failed reads, with 60 distinct pages identified. The phone restarted into Android on slot A without intervention.

[Run 61](docs/hardware.md#2026-12-27--run-61--grouped-startup-disk) retained 83,554 additional pages while reducing the transfer by 102.61 MiB. It repeated the startup bar, completed 148 presentations and still showed both service IDs at 238 seconds. A userspace panic followed with launchd as the current task. The diagnostic grid identified 53 distinct missing pages. Android restarted automatically.

[Run 62](docs/hardware.md#2026-12-27--run-62--keeping-the-service-exits-visible) reached the four-minute reset with both service IDs in the last sample. The display stayed on the startup bar. The watchdog killed thermalmonitord, and the diagnostic grid identified 54 new pages. Android restarted automatically on slot A.

[Run 63](docs/hardware.md#2026-12-27--run-63--seven-minute-startup-window) recorded a SIGBUS exit from backboardd PID 65 and a watchdog exit from thermalmonitord PID 61. By 285 seconds the phone showed SpringBoard PID 31 and a new backboardd PID 184. A userspace panic ended the trial before the seven-minute limit. Android came back on slot A. The separate SMC fixture verified the new disk decoder and timed reset.

[Run 64](docs/hardware.md#2026-12-27--run-64--setup-resources-and-synchronous-composition) included PreBoard and requested synchronous composition for backboardd. The startup bar remained visible at five minutes. The last sample at 317 seconds showed the original SpringBoard and backboardd IDs and 192 presentations. The watchdog explicitly named thermalmonitord. Its executable and device configuration were fully present. Android returned automatically on slot A.

[Run 65](docs/hardware.md#2026-12-27--run-65--reading-the-thermal-report) read 28 real Qualcomm temperature inputs while the phone was booting. The iOS watchdog separately named missing sensor IDs including TG0B, TG0V, mic2, Prs0 and TP1A. Both UI processes kept their IDs through 302 seconds. The display stayed on the bar and the phone returned to Android on slot A.

[Run 66](docs/hardware.md#2026-12-27--run-66--battery-gauge-on-se7) captured all 49 names monitored by the iPhone thermal profile in a single watchdog report. [Run 67](docs/hardware.md#2026-12-27--run-67--retaining-the-relay-clock-vote) read the Pixel fuel gauge ID over I²C. [Run 68](docs/hardware.md#2026-12-27--run-68--fresh-data-volume-version) published the first live battery readings in the I/O Registry and tested [build metadata for a fresh data volume](docs/comparison.md#data-migration-on-first-start).

[Run 70](docs/hardware.md#2026-12-27--run-70--restoring-the-data-volume-template) restored the data volume template and confirmed seven live temperature channels. [Run 71](docs/hardware.md#2026-12-27--run-71--framework-coverage) filled gaps in seven of 101 selected UI and input libraries. [Run 72](docs/hardware.md#2026-12-27--run-72--gpu-and-neural-processor-temperatures) added the Snapdragon GPU and NPU readings. The missing list fell from 49 names to 39 and then to 31. Neither Setup nor PreBoard appeared in the two-second process samples. The last three runs ended on the console with a thermal watchdog report.

[Run 74](docs/hardware.md#2026-12-27--run-74--more-shared-libraries-in-a-smaller-ram-disk) added 35,774 pages while reducing the disk by 38.73 MiB. [Run 75](docs/hardware.md#2026-12-27--run-75--mi-9-service-directories-and-library-coverage) added 11 [fresh service directories](docs/relay.md#fresh-data-volume-template). The phone saw logging request and reply IDs in the same second for SpringBoard and backboardd. Four reads failed. The last sample at 203 seconds showed both processes and zero presentations. PID 1 requested a panic and Android returned automatically. The touchscreen driver stopped because the relay left all four bus pins in SPI mode.

[Run 76](docs/hardware.md#2026-12-27--run-76--leave-the-touchscreen-bus-to-xnu) reserved the touchscreen bus in the Linux relay. The original pin checks passed in XNU. At four seconds the console showed launchd and a [scanning digitizer](docs/touch.md#touchscreen-ownership-during-the-relay). By 169 seconds an authorized client had opened it, obtained a queue descriptor and registered a notification port. Both UI processes completed their first observed logging call within the same second as their respective attempts. At 225 seconds the screen showed nine failed reads. The phone restarted automatically. The final report was missed and the cause is unknown.

The [full-disk Coral VM](docs/trace.md) reads the three 24B156 containers from a read-only virtio drive. An earlier guest hit a CPU accounting assertion in `recount.c`. A later guest reached 20 watchdog check-ins and reported an expired backboardd service before the first swap. Run 61 covered all 269,720 distinct backing pages that guest requested. The phone and guest have different failure reports.

Earlier [QEMU reference runs](docs/qemu-reference.md) used the upstream kernel and loader without the Coral board code. Three independent builds passed the open input and graphics tests. Both iPhone 11 restores passed all 15 file checks. In all six reference startup attempts the cache loader aborted with the same AMFI lookup error after 19 seconds. [Captures and measurements](docs/qemu-reference.md#what-the-experiments-established) distinguish that failure from the open shell.

## 2026-12-26

* The HakiOS base is pinned at `af2c28996adea7dabcc63fe323a8170e1e8b9dd3`. Apple XNU is `xnu-12377.121.6` at `ac9718fb1af618d5ce8678d0dc6e8a58f252216f`.
* Built the unmodified kernel with Xcode 27.3 on Apple Silicon and with LLVM 19 in local ARM64 Docker. The Mac kernel reached the open APFS root in QEMU with a 6 GiB guest. Under TCG, PID 1 spawned two children which both exited 0. Under HVF the first child received signal 10. Use TCG for now.
* Upstream `make check` fails on this revision. The Mac's system Bash lacks `mapfile`. Linux lint reports stale Metal paths and a ShellCheck warning. The generated boot-argument reference also differs from the checked-in copy. Run the individual targets to see independent results.
* The external Coral package passes upstream board validation and header generation. Its SoC file describes the interrupt controller, CPU layout and PSCI. The boot path is Google's Android boot image v2 protocol. The generic UEFI loader alone is insufficient.
* The built-in QEMU platform booted our board-enabled kernel through UEFI. The open test root ran a child that returned zero. Both this and the stock Linux build reached a console on the Mac.
* [Display probe 01](docs/hardware.md) ran on a real Pixel 4 XL. The live map cleared the candidate window and Android came back after the timed restart. This image did not contain XNU.

* [XNU test 02](docs/hardware.md) through the direct Android bootloader entry ran the APFS, PID 1 and child checks on the Pixel. It stopped at the first timed sleep. The same image stalled on the same line in QEMU after correcting the timer wiring to match SM8150. Stock Android returned after a manual restart.

* [XNU tests 03–05](docs/hardware.md) passed on the Pixel with the timer on INTID 19. Each boot reached the IOSurface result, then returned to stock Android on the same slot after the timed restart. Both QEMU variants rendered the same frame and reset. The GIC fake-kernel suite passed seven upstream scenarios and thirteen new timer cases.
* Checked both iPhone 11 restore manifests and SHA-256 digests for 24B119 and 24B156. macOS Disk Utility opened the original OS and Cryptex1,SystemOS images read-only. The [local workflow](docs/userspace.md) keeps both releases separate and excludes Apple files from this repository.

* [Storage run 10](docs/storage.md) compared the first logical unit's primary GPT on the Pixel with independent Android and bootloader observations. Both CRCs passed, all 15 partition names and lengths matched, and the firmware queue was restored. ADB confirmed all 68 by-name mappings after the restart. This probe is separate from XNU.

Reproduce the [standalone display probe](docs/display.md) or the [direct XNU tests](docs/direct.md) locally. [UFS register sampling](docs/storage.md) showed an idle controller on the handset. The [photo gallery](docs/gallery.md) includes the first console and run 08, a fifth timed XNU success.

[Board runs 11–12](docs/platform.md) found a clear 4 GiB span. The indexed device-tree scan saved 17.2 seconds on hardware. [Run 13](docs/hardware.md) passed the same XNU graphics and child tests with 2815 MiB of kernel-visible RAM and returned to Android automatically in 102 seconds.

[Run 14](docs/buttons.md) polled all three PM8150 inputs on the Pixel through 5,348 successful reads. The [photos](docs/gallery.md) show live polling and no key events. The six down/up records in QEMU came from simulated inputs. [Run 15](docs/hardware.md) repeated the identical image and verified all three physical buttons through the XNU queue. Each produced one press and one release.

[Run 16](docs/touch.md) identified the two touchscreen supply addresses, clock state and pin mux on the Pixel. The probe was passive.

[Run 17](docs/touch.md#pixel-readings--run-17) verified the QUP0 SE4 clock vote, SPI firmware and empty FIFOs under XNU on the Pixel. Android returned on slot A in 102 seconds.

[Run 18](docs/gallery.md#st-ftm5-identification--run-18) verified both regulator acknowledgements, the controller-ready event and the physical FTM5 chip ID under XNU. ADB found the Android `fts` device with the expected axes after reset.

[Run 19](docs/gallery.md#first-finger-drawing--run-19) tracked a finger on the Pixel under XNU. A user drew a smiley. The final panel showed 1 tap, 12 drags, 1,039 motion records and 13 releases. The timed restart returned to Android on the same slot.

[Run 20](docs/platform.md#pixel-timings--run-20) verified that PSCI reported only CPU 0 running. On this phone the aligned loader copy took 30.1 ms per MiB against a 565.1 ms byte reference.

[Runs 21–23](docs/smp.md) brought up two, four and eight CPUs under XNU on the Pixel. All three showed the expected CPU mask, a successful child process and automatic Android recovery on slot A.

[Run 24](docs/gallery.md#upper-four-gib--run-24) increased the validated range to 4 GiB. XNU reported 4,095 MiB on eight CPUs and restarted the Pixel automatically.

[Runs 25–26](docs/memory.md) verified the bank layout and ran XNU with 5,119 MiB and all eight CPUs on the Pixel. The APFS child exited successfully and Android returned on slot A in 90 seconds.

[Run 27](docs/display.md#read-only-te-measurement) measured a stable 60 Hz signal on the phone. The 90 Hz mode is present in the board description and Android.

[Run 28](docs/smp.md#worker-dispatch) observed work on all eight CPUs and verified 2 GiB in user space. [Reference ports](docs/comparison.md) use different CPU startup strategies.

[Run 29](docs/gallery.md#starting-on-the-performance-core--run-29) started XNU on physical core 7. All eight CPUs ran the load test using the default scheduler. The Pixel returned to Android after 89 seconds.

[Run 30](docs/gallery.md#ios-272-volume-reads--run-30) switched XNU to a read-only iOS 27.2 System root in RAM, mounted both Cryptexes and matched 15 file transfers on the handset. No core reported ISAR1 address or generic pointer authentication. A [separate Mac VM](docs/userspace.md) started Apple's launchd and stopped at `launchd_cache_loader` with `Unable to find AMFI`. There is no SpringBoard result.

[Run 31](docs/gallery.md#ios-2721-volume-reads--run-31) repeated the three read-only mounts and 15 file checks on the Pixel with iOS 27.2.1 build 24B156. All 15 matched. The phone returned to stock Android on slot A after 90 seconds.

[Runs 32 and 33](docs/hardware.md#usb-timing-evidence) tested the [kernel profile](docs/userspace.md#checking-the-boot-profile) with 25- and 45-second success intervals. Both emulators reported all six conditions and 15 matching file reads. The physical Pixel returned to stock Android twice. The estimated Android kernel start moved by 19.91 seconds, consistent with the expected delay. These are USB-only observations. The full-disk VM still stopped at the AMFI lookup on 24B119 and 24B156 with four and eight CPUs.
