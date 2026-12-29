# Adreno 640 and Metal

On the Pixel 4 XL, [run 109](photos/gpu-109.jpg) stopped at **`GPU E5 COMMAND DB`**, before CX power, and iOS continued in software. The driver required `gfx.lvl` at RPMh `0x30090`. That number is the third constant in Google's GMU power sequence. Coral's database has the graphics rail at `0x30050`. The driver now finds the rails by name and checks only their corner tables, as Linux, Flame and Relish do. **The correction has not run on the phone.** The photo cuts off the `GPU DETAIL` row, so the cause is inferred from the address.

If step 5 fails again, `GPU DETAIL` says why: `0000RREE` for a failed lookup (rail 0 GFX, 1 CX, 2 MX, then the database error), `0001000B` for an unknown speed bin B, and `0002LLLL`, `0003LLLL` or `0004LLLL` for GFX, CX or MX whose table ends at corner L.

Sections 1 to 5 describe the original design. [The kernel driver](#the-kernel-driver) describes the implementation.

iOS draws the Setup greeting, Liquid Glass and the default wallpaper through Metal. Without a Metal device those areas stay black and Core Animation draws the rest on the CPU. The Pixel's GPU is an Adreno 640 v2. Ports already drive the same part under iOS 16 on the [Pixel 4](https://github.com/NWylynko/ios-flame/tree/745c4341af86089efb0df851fa8a27fb8face624), iOS 27.2 on the [OnePlus 7 Pro](https://github.com/project-relish/relish-xnu-sm8150/tree/fe05d36b5e7c43bb2638d3c293d040f6f5f362b9) and Core Animation from 24B156 on the [Mi 9](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/tree/8205f6261fcad999bb2dd76b24e578662f9b92ca).

## 1. Kernel source

Take the bring-up from Relish's `bsd/dev/sweet_gpu.c` (4,491 lines), with Flame's values wherever firmware or the memory map is involved.

| Source | For | Against |
| --- | --- | --- |
| Relish | Complete path on iOS 27.2: power, recovery, sleep, interrupts, per-client address windows. Each stage stops on failure | Memory map, zap loading and helpers are for OnePlus and another kernel |
| Flame 0095–0122 | Google firmware and the same reservations. Zap loading worked at the address this phone uses | iOS 16, older XNU, no clock gating or register protection |
| Cepheus | HakiOS base and 24B156 | Bring-up depends on a resident U-Boot that holds the power rails. The Pixel has no such loader |
| [Sunfish](https://github.com/lopro104/hakios_device_google_sunfish/tree/6a6de55a0e0fc3019e83b21c87d38a55244b88a6) | HakiOS and Google's bootloader, iOS 27 Metal | Adreno 618: other firmware format, clocks and limits. Useful as a pattern for the integration |

### Take

New files under `drivers/`, renamed `coral_gpu_*`:

| From `sweet_gpu.c` | Lines | Use |
| --- | --- | --- |
| `rd`, `wr`, `rd64`, `wr64`, `wait_bits`, `branch_on` | 148–218, 397–412 | Single-register loads and stores. A hypervisor can only emulate those |
| `gpu_stage2` | 271–364 | CX switch, GMU clock, interface clocks. Drop the ITCM pattern test after M2 passes once |
| `pt_map`, `gpu_fw_blocks`, `gpu_smmu_gmu_context`, `gpu_stage3` | 414–594 | GMU page tables and firmware placement. Replace `gpu_gmem_setup` with the private range below |
| `gpu_hfi_table_init`, `gpu_rpmh_init`, `gpu_rpmh_start`, `gpu_fw_tcm_load`, `gpu_stage4` | 615–813 | GMU cold boot |
| `hfi_send*`, `arc_vote`, `gpu_stage5`, `gpu_stage6` | 844–1190 | Performance table and GX power |
| `gpu_smmu_gpu_context`, `gpu_hw_regs`, `gpu_stage7`, `gpu_stage8` | 1192–1626 | GPU registers, ring, first packets |
| `gpu_zap_load`, `gpu_stage9`, `gpu_stage10` | 1737–2049 | Zap load, with the changes in section 2, then the indirect buffer and fence test |
| `be_*`, `redwood_gpu_*`, `sweet_gpu_window_*`, `sweet_gpu_map_at`, `sweet_gpu_unmap_at`, `sweet_gpu_submit_v2`, `sweet_gpu_wait_fence_ns`, `sweet_gpu_pool_*` | 2077–3560, 4096–4260 | Address windows, submission, fences |
| `sweet_gpu_recover_locked` | 2911–3035 | Hang recovery, from M4 |
| `gpu_gov_*` | 2150–2460 | Frequency control, from M5 and only with the thermal ceiling in section 3 |

Also `iokit/Kernel/arm/SweetAccelerator.cpp` (1,448 lines) and `SweetGPUABI.h` for M4. Leave out its unified-memory paths and submit manifests at first.

### Drop

- `RedwoodGPU.cpp`. HakiOS already has the maintained version as [`BoardGPU.cpp`](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/drivers/iokit/BoardGPU.cpp) over the same functions under the names `hakios_gpu_*`. Export those names from the Coral core too. Both userlands then have a kernel interface. The base always compiles `adreno.c`, which defines the same symbols, so the Coral patch must exclude it.
- `gpu_ddr_vote` and `sweet_gpu_memory`. They hold DDR at its top level while the display is on. Measure first.
- `gpu_sleep_*` until M5 has passed.
- The M2 scaler, video, camera and capture hooks.
- `SweetFramebuffer.cpp`. Keep MiniIOMobileFramebuffer. Port only the rule that a swap waits for the submitting process's last fence (`sweet_mtl_pid_submits`).

### Helpers to replace

| Relish | Coral |
| --- | --- |
| `sweet_cmd_db_aux` | [`coral_gpu_rail`](../drivers/coral_gpu.h), tested here |
| `sweet_rpmh_write` | One shared request path, section 3 |
| `scm_call_svc`, bounded at 1,000 resumes | HakiOS `scm.h`, which resumes an interrupted call until TrustZone finishes it. Giving up halfway leaves the session open |
| `sweet_gic_enable_spi` and the edit in `sleh.c` | `gic_v3_spi_attach`, already used by [LMH](../drivers/coral_lmh_irq.h) |
| `sweet_quiet_ms`, `sweet_display_off`, `sweet_lowpower` | Not needed before sleep support |
| `kmem_alloc_contig` | Private range, section 2 |
| Firmware from `/sweet-gpu` in the device tree | The same idea in [`loader/adt.c`](../loader/adt.c), with size and SHA-256 fixed at build time |

### Licences

| Part | Licence | Consequence |
| --- | --- | --- |
| Relish kernel | The files carry no licence header. The repository ships only Apple's licence, and its predecessor states APSL 2.0 for the XNU patches | Treat as APSL 2.0 and record it in [NOTICE](../NOTICE.md). Ask upstream to confirm |
| Flame kernel patches | APSL 2.0 by its credits, shim MIT | As already recorded for the ST driver |
| `SweetGPUABI.h` | MIT | Fine |
| Linux msm and KGSL | GPL 2.0 | Facts only. `a640_hwcg[]` and `a6xx_protect[]` in Relish reproduce Linux tables. **Do not copy either table.** M3 does not need them: Flame runs without both. For M5, derive the protected ranges from Mesa's MIT register XML and enable clock gating last |
| Mesa, relish-gpu, relish-shim, HakiosMetal, Arcturus | MIT | Fine |
| UniXNU, including the PAC lowering script | BSD-2-Clause-Patent | Fine |
| metal2vulkan | GPL 2.0+ or LGPL 3.0+ | Userland only, never in this repository or the kernel |
| GMU, SQE and zap firmware | Qualcomm and Google | Read from this phone's own vendor image. Never commit |

## 2. This phone

Values marked *tree* come from Google's sources at the kernel commit this port cites: [GPU](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/qcom/sm8150-gpu.dtsi), [v2 overrides](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/qcom/sm8150-v2.dtsi), [SMMU](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/qcom/msm-arm-smmu-sm8150-v2.dtsi), [power switches](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/qcom/sm8150-gdsc.dtsi) and [Pixel memory](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/google/sm8150-floral-memory.dtsi). M1 compares the live tree with them.

| Item | Value |
| --- | --- |
| GPU, chip ID | `0x02c00000` + `0x40000`, `0x06040001`, 1 MiB GMEM |
| GMU, its RSC | `0x02c6a000` + `0x30000`, RSC at `+0x23000` |
| PDC config, sequence | `0x0b290000`, `0x0b490000`. The v1 tree has `0x0b280000` and `0x0b480000` |
| GPUCC | `0x02c90000` + `0x9000`. CX switch `+0x106c`, GX switch `+0x100c`, GMU clock `+0x1120` |
| GPU SMMU | `0x02ca0000` + `0x10000`. GPU stream 0 mask `0x401`, secure 2, GMU 4 and 5, mask `0x400` |
| Interrupts | GPU SPI 300 (INTID 332), HFI 304 (336), GMU 305 (337), SMMU 674 and 681–688 |
| Speed bin | Word at `0x00784130`, bits 31:29. Bin 0 tops out at 585 MHz, bin 1 at 675 MHz |
| Bank bit, UBWC | Highest bank bit 15, UBWC mode 3. Flame and Relish both program 15 |
| Clocks | GCC `0x71004` config, `0x7100c` memory NoC, `0x71018` SNoC, `0x71154` DDR. GMU 200 MHz from GPLL0 |
| Rails | `gfx.lvl` at RPMh `0x30050`, `cx.lvl` at `0x30000`, `mx.lvl` at `0x30010`. Looked up by name. The `0x30090` in Google's GMU power sequence is a separate constant |
| Zap | PAS ID 13, region `0x9a915000` + `0x2000`, no-map |

Three Relish addresses must not reach this phone:

1. **Zap metadata at `0xf0000000`.** On this phone that is XNU's own RAM and inside the slot reserved for md0. Use `0xbcbf0000`.
2. **Zap image in 2 MiB of kernel memory.** TrustZone takes the pages, and later kernel access to them faults. OnePlus firmware refused the reserved region. Flame's Google firmware [accepted `0x9a915000`](https://github.com/NWylynko/ios-flame/blob/745c4341af86089efb0df851fa8a27fb8face624/shim/gpuprobe.c#L714) with status 0. If Coral refuses it, stop and keep the software renderer.
3. **All five default pool ranges.** One lies beyond the end of RAM and two inside XNU's window. The fourth overlaps our first range. The fifth contains Google's debug and ramoops regions from `0xa47ef000`.

### Memory

XNU owns `0xc0000000..0x200000000`. The lower bank ends at `0xbcc00000` and holds 26 fixed reservations:

| Range | MiB | Contents |
| --- | ---: | --- |
| `80000000..85700000` | 87 | Boot image, payload, UFS DMA pool, FDT. Never use |
| `85700000..9c300000` | 364 | Hypervisor, TrustZone, modem, DSP, zap, SLPI, with small gaps. Never use |
| `9c400000..9fc00000` | 56 | Splash, then QSEECOM |
| **`9fc00000..a4600000`** | **74** | **Pool, second** |
| `a47ef000..a4c10000` | 4 | Debug information and ramoops |
| `a4c10000..a8800000` | 60 | Free. Keep for a later DSP or radio driver |
| `a8800000..ac800000` | 64 | Face authentication firmware |
| **`ac800000..bc800000`** | **256** | **Pool, first** |
| **`bc800000..bcc00000`** | **4** | **Private: GMU 1 MiB, ring and SQE 1 MiB, page tables, zap metadata in the last 64 KiB** |

That is 330 MiB for clients. `ac800000..bac00000` is also the [candidate placement](memory.md#boot-policy) for eight Android DMA requests. No current driver places them. A driver that does must take its memory from the 60 MiB gap or shrink this pool.

Use whole 2 MiB blocks and map nothing else around them. Flame found that cacheable 2 MiB mappings next to secure regions let the CPU speculate into them.

330 MiB is less than Flame's 944 MiB or Relish's 2 GiB. Flame measured 69–96 MiB for backboardd and about 32 MiB for SpringBoard after trimming, on a panel with 56% as many pixels. Start with a 96 MiB cap for each other process and keep the last 128 MiB for those two. Drawing at 828 × 1792 would cut render targets to a third. If M5 runs out, take 256 MiB from the top of the upper bank through `CORAL_HI_END`. Do not use Relish's unified memory first: its documents report corruption, and only its latest build claims to be free of it.

**Check live before use:** the tree comparison and pool check in M1, then in M2 a CPU write and readback of every 2 MiB block with the MMU mapping to be used, then in M3 a GPU write to the first and last page of each range. A clear tree does not prove that the memory protection units allow access.

## 3. Shared hardware

| Resource | Conflict | Rule |
| --- | --- | --- |
| RPMh command slots | [`coral_power.h`](../drivers/coral_power.h) uses the two active slots for touch and LMH supplies, refuses anything else and quarantines the path after a timeout. HakiOS `rpmh.h` uses slot 0 | M2 to M4 need no application vote: the GMU votes through its own controller. Before any CPU-side vote, move both paths behind one function under `hakios_rpmh_lock` that honours the quarantine flag |
| CX rail | Nobody votes CX for the GPU. Flame and Relish rely on UFS and CPUs keeping it up. Google also gives the CX switch an AOP mailbox, which neither port uses | Log the CX state at every stage. Stop if it changes |
| SMMU | The GPU has its own. UFS and display do not use it | Refuse if M1 finds valid stream entries that are not ours |
| Interrupts | LMH uses 64 and 65. HakiOS allows 48 attached SPIs | Attach 332 in M4. Poll before that, as Flame did. Leave 336 and 337 masked |
| TrustZone | LMH and PoP votes also make SMCs | Finish LMH setup first, then serialize the four zap calls with it |
| Governor | [`coral_governor.h`](../drivers/coral_governor.h) already reads both GPU sensors every 10 ms and powers off at 125 °C. It has no GPU frequency control | See below |
| Display | MiniIOMobileFramebuffer publishes `IOAcceleratorES` with no user client. With `metal=1` it names `HakiosMetal` with the class `ArcturusDevice`, the plug-in in the pinned base | A patch adds the user client class and selects the plug-in name, only after M3 succeeds in that boot |

**Thermal.** Google steps the GPU down from [85 °C, sampled every 10 ms](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/qcom/sm8150-thermal.dtsi), and limits it by skin temperature from 46 °C. Relish starts at the top frequency and leaves heat to firmware. Do not copy that. Hold 257 MHz through M4. M5 needs a ceiling fed from the existing governor sample: one level down per sample at 85 °C, 257 MHz when a sensor is missing, no clients above the shutdown margin. The skin limits need the numeric rows from the phone's own `thermal-engine` file.

**Execution and signing.** HakiOS accepts ad hoc signatures, marks them as platform binaries and permits inserted libraries, so the plug-in needs no entitlement change. Its code must be plain arm64 or have its pointer authentication lowered, because this CPU has none and each such instruction traps.

**iOS build.** Relish runs 27.2 (24B119) and this port 27.2.1 (24B156). The UniXNU frontend patches QuartzCore at addresses from iPadOS 24A446. Relish's newest frontend diff disables that on every other build. Confirm that check is present in the binary: without it the plug-in writes to wrong addresses in backboardd. The kernel interface does not depend on the iOS build.

## 4. Userland

Two stacks fit the same kernel core:

| | Relish | HakiosMetal |
| --- | --- | --- |
| Path | UniXNU frontend, relish-metal, Mesa freedreno | One plug-in with AIR, NIR and ir3 inside |
| Kernel interface | NativeAdreno, `SweetAccelerator.cpp` | `BoardGPU.cpp`, already in the pinned base |
| A640 with 24B156 | Not shown. 24B119 on OnePlus | Reported working on the Mi 9, built with `HAKIOS_METAL_A640=1` |
| Reproducible from public sources | **No.** `build-m4.sh` needs six metal2vulkan patches from a `metal-work` directory. None is in relish-gpu, ProjectRelish or the listed files of relish-userland | Appears so, all in the Cepheus tree |
| Licence | MIT linked with LGPL 3.0+ or GPL 2.0+ | MIT |

Use Relish's `m2test` to prove the kernel interface in M4. **Choose HakiosMetal for M5** unless Relish publishes the missing patches. The older stock path (UniXNU frontend, metal2vulkan, Turnip) can be built without them. [The Metal plug-in](metal.md) describes what was built.

### Pinned sources

| Repository | Commit |
| --- | --- |
| relish-xnu-sm8150 | `fe05d36b5e7c43bb2638d3c293d040f6f5f362b9` |
| relish-gpu | `d504aedcf22ccec2752ffad87d56049cd1ef31e1` |
| relish-shim | `1042b8c73199bfd70462a92edc932acaa00e6bac` |
| Cepheus, for HakiosMetal | `8205f6261fcad999bb2dd76b24e578662f9b92ca` |
| Mesa, for relish-gpu and Turnip | `85fda3b36405bcaea8bffc64aa4f2651dc90770d` |
| UniXNU, Turnip patches as Relish pins them | `453f1a893a923c81c99efc2ca08a4f4bd69312d3` |
| UniXNU AdrenoMetal, base of Relish's frontend diff | `e349d5a21c1f0644180f33ac88097b05fda8f966` |
| metal2vulkan | `720ef1ce9ae2a2068999a8675717418b9416283e` |

HakiosMetal downloads Mesa 25.0.7, checks its SHA-256 and applies its own patches. The Cepheus kernel names its class `HakiosMetalDevice`, the pinned base `ArcturusDevice`, so the Coral patch must match the plug-in that is built. `NativeAdrenoABI.h` is the same file as `SweetGPUABI.h`.

### Tools

Full Xcode with the iPhoneOS 27 SDK and the Metal compiler. The Command Line Tools alone cannot build any of it. Also Homebrew LLVM, bison 3, flex, ninja, glslang, a Python environment with meson, mako, pyyaml and packaging, and for Relish, Rust 1.98.0 with `rust-src`.

`build-m1.sh` builds `m1test` for macOS only. For iOS, use `TARGET=ios27 TARGETS=relish-m2test sh build-m2.sh`, or port the m1 link step. That iOS target is untested here.

### Placement

A Relish bundle takes 53 MB per install and the first stage is exactly 4 MiB, so neither bundle fits there. System is verified and read-only.

- Put the bundle on the writable Data volume under a root-owned directory. Check its size and SHA-256 from the first stage on every boot.
- Metal looks only in `/System/Library/Extensions`. Mount a RAM filesystem over it with `MNT_UNION`, as the stage does for `/usr/lib`, and link or bind the bundle there. **Unverified:** whether Metal follows a link out of System, and whether sandboxed processes can read the target. Test both before M5.
- Put the shader cache on Data too, in a directory keyed by driver build. Precompile before backboardd uses it. Relish measured stalls near one second for a cold compile.
- Volatile startup profiles have no Data volume. They stay on the software renderer.

### Which processes get Metal

Relish's list is `/var/local/relish-metal-clients`: one process name per line, `*` for all, `-NAME` for never, and `?NAME` for a guard that falls back after three deaths within 30 seconds. It chooses between two GPU drivers. It does **not** choose the software renderer.

A real fallback has to happen in the kernel. Once the service names a plug-in, a failed Metal device tends to abort the process. So:

1. Publish without a plug-in name, as today.
2. Name the plug-in only after M3 passes, before launchd starts.
3. The user client checks the caller against a list: `backboardd` first, more names later. In the plug-in, return no device to anything else.
4. PID 1 writes a marker on Data before naming the plug-in and clears it after the first presented frame. If the marker is still there on the next boot, use the software renderer.

## 5. Milestones

Every phone step is a temporary `fastboot boot`. Nothing is flashed. M2 to M4 must not use a profile with writable Data: a hang there would interrupt APFS writes. Use the read or volatile profile and run the GPU steps before launchd.

| | Work | Pass | Fail and abort |
| --- | --- | --- | --- |
| M1 | Read-only survey, below | `TREE CHECK 0`, `POOL MIB HEX 14A`, a valid fuse, and corners starting `01` | Amber page. It restarts by itself after 60 s |
| M2 | `coral_gpu=5`: CX, GMU memory, firmware, HFI | GMU result good, performance table acknowledged, SMMU fault registers zero | First failed stage is named. GMU goes back into reset, software renderer stays |
| M3 | `coral_gpu=10`: GX at 257 MHz, ring, zap, fence | Three zap calls return 0, scratch words and fence match, both pool ranges written by the GPU | Same. Never retry the zap in the same boot |
| M4 | User client, one test process from PID 1 | `m2test`: 4096 of 4096 values, ten runs, then a client killed mid-job with no leak and no fault | Client closed, plug-in never named |
| M5 | Plug-in for backboardd only, thermal ceiling, interrupt | 10 minutes of composed frames, no GPU recovery, GPU sensors below 85 °C, marker cleared | Crash guard and marker return to software |
| M6 | SpringBoard, PosterBoard, Setup | Setup greeting visible, swipe works, wallpaper drawn, pool stays above its reserve | Remove the process from the list |

### What can hang the phone

- **An access to a stopped block.** The load never completes and no fault is raised, so the reset-on-fault vector cannot help. Relish crashed this way on the SMMU ID registers. M1 checks each clock first and prints the block's name before reading it.
- **A hypervisor or TrustZone refusal.** The reset may come at once or many seconds after the access. HakiOS notes one after 17 seconds.
- **A wrong page table.** The GMU or GPU writes over memory. This is why their own memory stays outside XNU's window.
- **A GX power failure.** The GMU stops answering. Relish needs a full firmware reload to recover.

If the screen stops changing, photograph the last banner, then hold Power and Volume Down until the bootloader appears, and start Android from there. The image was only in RAM, so Android boots as before. Let the phone cool and check its battery level before the next try.

## 6. Risks and unknowns

- No evidence yet that this phone's zap image loads at `0x9a915000`. Flame proves it for the Pixel 4 only, and each image is signed for its product.
- Whether ABL leaves the config clock running on Coral. If it does not, M1 stops after GCC and M2 must enable the clock first.
- The production path can start from the Linux relay, not directly from ABL. The stock Linux drivers may leave the GPU in another state. M1 describes ABL only, so M2 must repeat every check.
- 330 MiB may be too small. This is the most likely reason to change the memory map.
- CPU mappings of the pool must be write-combined with no cacheable alias. That needs a check in this kernel, since Flame found a truncated physical address in an older XNU cache path above 4 GiB.
- GPU load adds heat to a phone already limited at 85 °C. The skin limits for the GPU are not implemented.
- Relish itself says iOS rendering is not dependable and that hangs have needed recovery work.
- Every process shares one GPU address space in this design. A client can be refused memory, but a malicious shader is not isolated from other clients.

## The kernel driver

`CORAL_GPU=1` is the default of the `data-*` profiles in [`lab/phone-dsu.sh`](../lab/phone-dsu.sh). `CORAL_GPU=0` builds HakiOS's own `adreno.c`, which stays off as before. Both images refuse the other kernel.

| File | Contents |
| --- | --- |
| [`coral_gpu_core.h`](../drivers/coral_gpu_core.h) | Every step, the ring, submissions, recovery. Runs unchanged in [`tests/gpu_core.c`](../tests/gpu_core.c) |
| [`coral_gpu_space.h`](../drivers/coral_gpu_space.h) | 2 GiB of client addresses and all their page tables |
| [`coral_gpu_policy.h`](../drivers/coral_gpu_policy.h) | Heat, speed, memory limits, withdrawal |
| [`coral_adreno.c`](../drivers/coral_adreno.c) | Mappings, TrustZone, the `hakios_gpu_*` functions, start and stop |
| [`tools/gpu_firmware.py`](../tools/gpu_firmware.py) | Four files from `private/google/gpu-fw` with fixed size and SHA-256, as a private header |
| [`tools/gpu_kernel.py`](../tools/gpu_kernel.py) | Start order, register access and firmware in the linked kernel |

The loader repeats the [M1 tree comparison](../loader/gpu_nodes.c) and passes `coral_gpu=0x1000` plus one bit per mismatch. The driver runs once in `bsd_init`, before the disk driver registers anything, and stops at the first failure. No step runs twice.

### Differences from the plan

- **Client memory is XNU's.** `BoardGPU.cpp` makes every buffer from ordinary write-combined kernel pages, and surfaces are XNU pages in any case. The 330 MiB pool is compared with the tree and otherwise left alone: a second allocator and 330 MiB of mappings would add ways to fail for memory nobody needs yet. Only the private 4 MiB is used. The CPU tests all of it but the metadata page. The GPU writes its first and last page, then one XNU page below 4 GiB and one wherever XNU gives it, through the calls a client uses.
- **Limits.** All programs together may hold 1 GiB of their own buffers, any one 384 MiB, and the last 256 MiB are for backboardd and SpringBoard. A buffer is at most 256 MiB.
- **GMU clock.** 19.2 MHz from the crystal and no wait for the RSC acknowledgement, as ios-flame runs Google's firmware. Relish's 200 MHz needs a PLL vote, and its wait would fail here.
- **SMMU matches** use masks for streams 0, 4 and 5. One that does not read back ends the start.
- **No interrupt.** `BoardGPU.cpp` polls the fence word. SPI 300, 304 and 305 stay masked.
- **Hangs.** Four seconds without progress reset the graphics half, at most eight times. ios-flame's sequence resumes the zap image instead of loading it again. If that fails the GPU's stream is cut first, then its memory may be reused.
- **Without protection.** Clock gating and `CP_PROTECT` are not programmed. A program that can submit work can write any GPU register.

### Speed and heat

The start is at 257 MHz. The [governor](../drivers/coral_governor.h) passes both GPU sensors on every 10 ms sample. From 85 °C the ceiling falls one level per sample. It rises one level after a second at or below 80 °C. A missing sensor or a sample older than 200 ms means 257 MHz. From 110 °C no new work starts until 100 °C. Load moves the speed below the ceiling every 50 ms, up to 585 MHz.

### Metal

`IOAcceleratorES` gets `MetalPluginName = HakiosMetal` and `MetalPluginClassName = HakiosMetalDevice` after the last step. If backboardd exits twice within five minutes, or the GPU stops for good, both names are removed in the exit path, before launchd can start it again. The panel says `METAL OFF` for a minute.

### On the panel

Before the live view appears the text console prints `CORAL GPU <number> <step>`. The live view shows one line near the bottom, painted before the step touches the hardware.

| Line | Meaning |
| --- | --- |
| `GPU 13 GMU MESSAGES` | This step is running. If the picture is frozen, it is the one that hung |
| `GPU E13 GMU MESSAGES`, `GPU DETAIL …` | It failed. The GPU is parked and iOS starts with the software renderer |
| `METAL 257/499 R0` | Current speed, ceiling, recoveries. `HOT` while new work waits |
| `GPU 257/257 R0` in amber | Works, but the plug-in could not be named |

Steps: 1 tree, 2 heat sensors, 3 CPU memory, 4 clock state, 5 command database, 6 CX, 7 GMU clock, 8 SMMU state, 9 GMU tables, 10 sequencer, 11 GMU firmware, 12 GMU start, 13 messages, 14 GX, 15 GPU tables, 16 GPU registers, 17 command core, 18 to 21 zap image, 22 secure mode, 23 buffer and fence, 24 GPU memory, 25 service, 26 ready.

A step that never ends while the other processors run restarts the phone after a minute with `GPU STUCK AT` and the number. If the whole picture freezes, use the keys as described [above](#what-can-hang-the-phone).

`kern.hakios.coral_gpu` holds the same numbers and `kern.hakios.gpu_memory` lists each program's buffers.

### Checks

`python3 -B tests/test_gpu.py -v` runs the whole start against a model that aborts on any access real hardware would never answer, walks the same page tables and executes the ring. It breaks 34 things one at a time and checks the step that is named, that nothing runs after it and that TrustZone is never asked twice. [`tests/gpu_glue.c`](../tests/gpu_glue.c) runs the kernel file itself on the same model: refusal, hang, recovery, heat, withdrawal and the end of a run. `lab/verify.sh` adds the linked kernel. None of this shows that this phone's firmware behaves like the model.

## M1: read-only survey

```sh
python3 -B tests/test_gpu.py -v
bash lab/arm64.sh gpu
python3 tools/bootimg.py --kind gpu
python3 tools/bootimg.py --kind gpu --check
```

[`loader/gpu.c`](../loader/gpu.c) is a standalone image like the [touch survey](touch.md). It contains no XNU. It writes only to its own memory and the splash buffer, makes no TrustZone call except the final PSCI restart, and starts no clock. [`loader/gpu_nodes.c`](../loader/gpu_nodes.c) compares the live tree first. If any register block differs, no graphics register is read.

[`drivers/coral_gpu.h`](../drivers/coral_gpu.h) holds the gates. A branch counts as running only when software requested it **and** hardware reports it on.

| Reads | Only if |
| --- | --- |
| Four GCC branches | The tree matches |
| GPUCC switches and clocks | The GCC config branch runs |
| Command database, speed fuse | The database lies in its reserved range |
| Three GMU words | CX is powered, the GMU clock root is on, and its AHB, crystal and core branches run |
| Three SMMU ID words | All of that, plus the memory NoC and SNoC branches |

| Row | Meaning |
| --- | --- |
| `TREE CHECK` | One bit per mismatch: 1 GPU, 2 power levels, 4 GMU, 8 SMMU, 10 streams, 20 zap, 40 GPUCC, 80 switches, 100 RPMh, 200 pool |
| `POOL MIB HEX` | `14A` is 330 MiB clear. Zero means a conflict |
| `GCC BRANCHES`, `CC BRANCHES` | One byte each: config, memory NoC, SNoC, DDR, then AHB, crystal, GMU, GX. `80` set means off, `01` requested |
| `CX SWITCH`, `CX CONTROL`, `GX SWITCH` | Raw words. Bit 31 powered, bit 0 collapse requested |
| `GMU CLOCK` | Bit 31 root off. Bits 18:16 source, bits 12:8 divider |
| `SPEED FUSE` | Raw word. The top three bits are the bin |
| `RAILS` | Low address bytes of gfx, cx, mx, then the database error. `50001000` expected |
| `CORNERS` | `01` if every needed voltage corner exists, then the number of corners for gfx, cx, mx |
| `GMU`, `SMMU ID` | Zero when not read |
| `READ MASK` | 1 GCC, 2 GPUCC, 4 fuse, 8 GMU, 10 SMMU |

`GMU OFF / SAFE` is the expected result: ABL has no use for the GPU, so CX should be off. The host tests cover every combination of gate states, damaged databases and changed tree nodes. They use a synthetic tree built from Google's published values. With the lab present they also run the factory tree through the pinned libfdt. They cannot show that a register is safe to read on the phone. The board VM has no model of these blocks, so there is no VM test for this image.
