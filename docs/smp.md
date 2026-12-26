# Secondary CPUs on the Pixel 4 XL

The [firmware probe](platform.md) found the boot CPU on and seven secondary CPUs off. The direct loader now offers two, four and eight CPU profiles. Each uses the same RAM range, timer interrupt, APFS image and 45-second restart as the single-core graphics test. These profiles leave the touch, button and UFS drivers inactive.

## What counts as a pass

1. The device tree must describe the expected CPU map. The loader checks PSCI availability, the boot CPU and the state of every requested secondary. A missing secondary causes a reset before XNU.
2. The generated Apple device tree supplies consecutive logical IDs. The phone uses `reg = id << 8` for MPIDR Aff1. The reference VM uses `reg = id` for Aff0. Only the first CPU starts in the running state.
3. XNU starts secondaries via its PSCI path. As each CPU reaches `kIOCPUStateRunning`, it compares its own MPIDR with the configured physical ID, then atomically records its bit in a mask. A mismatch sets a sticky error bit.
4. Our PID 1 checks the join and affinity masks, `hw.ncpu`, `hw.activecpu`, available memory, APFS and a child process. It draws **SCHEDULER OK** only after all checks pass. The mask is decimal. Expect 3 for two CPUs, 15 for four and 255 for eight.

This verifies startup and scheduler accounting. A mask alone cannot establish sustained load distribution, frequency scaling, sleep or thermal stability. Cluster tags and clock hints are configuration values.

## Local reproduction

Prepare the two [direct boot environments](direct.md) first. Run these commands in the project checkout. They never address a USB device.

```sh
bash lab/ramkernel.sh
bash lab/ramroot.sh
bash lab/linux.sh qemu
cores=2
bash lab/arm64.sh "virt$cores"
python3 tools/boot_xnu.py --cpus "$cores"
bash lab/arm64.sh "smp$cores"
python3 tools/bootimg.py --kind "smp$cores"
bash lab/verify.sh "smp$cores"
bash lab/phone-vm.sh "smp$cores"
```

The reference VM has serial output, HVC, a 62.5 MHz counter and Aff0. The second VM runs the exact audited phone Image with SMC, a 19.2 MHz counter, the Pixel timer route and Aff1. It checks the rendered counters, pixel equality against the reference, and a timed reset. It also exercises missing CPUs and reservations at both ends of the RAM window and in the DMA space. The virtual CPU model cannot reproduce all silicon behavior.

Both two-core VMs passed with a frame SHA-256 of `8a57b6dfd7dd53c5f6672ed0ed81137770e8b9e3aa6761def72545194f1ae147` and timed resets. A one-core reference regression retained its previous framebuffer hash.

## Core bring-up

| CPUs requested | Reference VM | Pixel image in VM | Phone | Join mask |
| ---: | --- | --- | --- | ---: |
| 2 | pass | pass | [run 21](photos/smp2-21.png) | 3 |
| 4 | pass | pass | [run 22](photos/smp4-22.png) | 15 |
| 8 | pass | pass | [run 23](photos/smp8-23.png) | 255 |

Each guest booted the open APFS test root, launched a child that exited zero and displayed all requested CPUs as active. The [run log](hardware.md) records checksums and recovery details. The two, four and eight CPU comparisons used 2,815 MiB in XNU.

## Worker dispatch

Joining all eight CPUs is necessary but insufficient. The `load` root asks eight BSD threads to fill disjoint 256 MiB segments of an anonymous 2 GiB mapping. A barrier prevents verification until the last store is published. Each thread checks a different worker's data in reverse page order. All 268,435,456 words have index-dependent values. Workers sample the logical CPU field of TPIDR_EL0 at each page, as defined by the pinned [XNU machine headers](https://github.com/apple-oss-distributions/xnu/blob/ac9718fb1af618d5ce8678d0dc6e8a58f252216f/osfmk/arm64/machine_machdep.h). The observed mask is a union across workers and time. It does not count simultaneous execution, verify the entire physical bank or establish sustained performance.

| Mac QEMU test | CPU join mask | Worker mask | Bad pages |
| --- | ---: | ---: | ---: |
| Stock Edge policy, E/P groups, CPU 0 boot | 255 | 15 | 0 |
| P-only topology control | 255 | 255 | 0 |
| E/P groups and `coral_spill=1` | 255 | 255 | 0 |

A separate experiment omitting cluster type failed before the first serial checkpoint. The generic kernel is built with AMP enabled. The one-group control was a temporary diagnostic. The two-group test retains the four efficiency and four performance CPUs. The [opt-in policy](../patches/0007-coral-spill.patch) permits weighted migration and work stealing from the efficiency group to the performance group on an efficiency-first boot. The existing performance-to-efficiency rule and real-time policy stay unchanged.

```sh
bash lab/ramkernel.sh
bash lab/ramroot.sh load
bash lab/arm64.sh virt8
python3 tests/test_load.py
python3 tools/boot_xnu.py --cpus 8 --load
bash lab/arm64.sh smp8
python3 tools/bootimg.py --kind smp8
bash lab/verify.sh smp8
bash lab/phone-vm.sh smp8 --load
```

Rebuild the root with `bash lab/ramroot.sh standard` before using the other test clients.

## Performance-first boot

The [reference loaders](comparison.md) support starting on a different core. The direct `prime` profile has no resident UEFI service. The [handoff](../loader/prime.h) uses [Arm PSCI](https://documentation-service.arm.com/static/6703a8b8d7e4b739d817e10d) to transfer control to physical core 7.

* Core 0 finishes the payload, starts core 7 with a separate stack and waits for acknowledgement.
* Core 7 checks its affinity, exception level, translation state and counter frequency. Core 0 calls CPU_OFF only after core 7 has acknowledged. The transfer has timeouts and requests a reset on failure.
* Core 7 checks that every other CPU is off, then enters XNU. The device tree maps logical 0–7 to physical 7–0, retaining the correct E and P identities. XNU restarts core 0 as logical CPU 7.
* The kernel compares each CPU's MPIDR with the generated table. It also reports the observed physical boot CPU. The `coral_first=7` argument specifies the expected ID. This profile omits `coral_spill`, using XNU's default performance-to-efficiency policy.

```sh
bash lab/ramkernel.sh
bash lab/ramroot.sh load
bash lab/arm64.sh vprime
python3 tools/boot_xnu.py --cpus 8 --prime --load
bash lab/arm64.sh prime
python3 tools/bootimg.py --kind prime
bash lab/verify.sh prime
bash lab/phone-vm.sh prime --load
```

The updated workload panel shows the observed boot core in the lower block. The prior panel showed the configured CPU count there. An eight-core launch followed by a worker mask of 255 requires core 0 to have rejoined. Performance and energy comparisons need physical measurements. TCG timings cannot predict the difference between the Pixel's core types.
