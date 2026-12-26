# Board map and memory ceiling

This temporary diagnostic reads the live device tree, CPU ID and counter. It draws inside the splash reservation. It never writes to the proposed memory window, reads peripherals or starts secondary CPUs. A match on this screen validates the firmware description. Hardware operation requires separate evidence.

```sh
python3 tests/test_map.py -v
bash lab/arm64.sh platform
python3 tools/bootimg.py --kind platform
python3 tools/bootimg.py --kind platform --check
bash lab/board-vm.sh platform
```

Use the [direct build setup](direct.md) and the local Linux QEMU build. No phone is attached to the VM. Its 6 GiB guest mapping differs from the synthetic FDT, so this test inspects proposed addresses without dereferencing them. The fixture describes the Pixel's intended memory layout.

* **Span MiB** counts whole MiB in one contiguous bank starting at physical 0x100000000. It stops at the first fixed reservation, dynamic pool allocation range, memreserve record, external initrd or bank boundary. A range crossing the base gives a span of zero. The existing direct XNU test still requires the first 1024 MiB to be free.
* **Timer IRQ** is the virtual timer's GIC interrupt number. **CPU map** requires eight distinct PSCI CPU entries with MPIDRs 0, 0x100 through 0x700. **LSE field** is the Atomics field in ID_AA64ISAR0_EL1. **Scan ms** is the time from the start of the C entry to the end of the checks.
* **Key map** checks the SM8150 SPMI arbiter and PM8150 on SID 0. Power and volume down use PON at 0x800. Volume up is active-low PMIC GPIO6.
* **ST FTS map** checks the ST touchscreen on GENI SPI at 0x890000, chip select 0, 10 MHz maximum, TLMM IRQ GPIO122, bus switch GPIO126 and reset GPIO127. It checks the phandle relationships in the actual tree. A similarly named FocalTech driver would speak a different protocol.

The host suite includes malformed headers, range overflow, overlap, missing memory, wrong interrupt topology and altered GPIO routing. The VM checks the exact audited ARM64 Image on Coral, Flame and four altered trees. It observes the result in RAM, checks display color and guard regions, and measures the 30-second restart.

## Run 11 · December 26, 2026

The [hardware setup](hardware.md) ran the [db221c0 build](https://github.com/AlkalineDevelopment/hakios-coral/tree/db221c01692a9f6f677aaf0435ced6bced85472b) with LLVM 23.1.8, the ABL v2 wrapper and `console=null`. The [camera photo](gallery.md) shows FDT MATCH and the expected 4096 MiB span. The two RAM banks, 26 fixed ranges, eight pools, timer 19, eight CPU entries, three key descriptions and one ST FTS connection agreed with the reference. LSE field 2. Initial scan time 20,646 ms. The emulator passed all six scenarios and reset after 30.1 seconds, with 143 ms for the reference scan. The processor and memory timings of TCG differ from those on a phone with its data cache off.

* Image SHA-256 `abe248c3cb8bac3ad54c8f719afc6454d429bb5b09f07468775b59c9c648ca78`
* Boot container SHA-256 `7bdced29366d3a20755243bba085583b67a848370a749a14e84a79d8bd3f6bb9`

Fastboot finished at 20:29:58 UTC. Android returned to slot A at 20:31:26 UTC (88 seconds, 28.6 °C). The next test will measure the same information with fewer device-tree traversals.

## Run 12 · Indexing the same tree

[697b521](https://github.com/AlkalineDevelopment/hakios-coral/tree/697b5219e73b74bfc26814c77c86715eaa9526a4) checks the full tree with libfdt and indexes the selected nodes in one traversal. It keeps the index on the stack for one invocation. It rejects duplicate memory descriptions and accepts the unit-address form of the RAM node. The head-to-head measurements below include all board checks and exclude the subsequent drawing.

| Environment | Run 11 | Run 12 | Time saved |
| --- | ---: | ---: | ---: |
| Pixel 4 XL | 20,646 ms | 3,452 ms | 17,194 ms |
| Local ARM64 QEMU | 143 ms | 27 ms | 116 ms |

All reported fields agreed across the two firmware runs. The same toolchain and boot arguments produced Image SHA-256 `697a5c02e61c9b12b47f3e3f49d93e7ec1ca635eaf1e678c57fbb04028074fbb` and boot container SHA-256 `7680bcf6cc3b8a71c78d69462e5f12ccd33b1977cd1acc163a96259cea4a8468`. Fastboot finished at 20:33:52 UTC, stock Android on A at 20:35:03 UTC (71 s, 28.6 °C). The VM reset after 30.0 s. The next test gives XNU a larger contiguous window.

## Firmware CPU availability and transfer cost

The `soc` probe first validates the live FDT. When the eight CPU nodes, timer and memory window agree with the reviewed map, it reads PSCI_VERSION and requests AFFINITY_INFO at level zero for MPIDRs `0x000` through `0x700` in steps of `0x100`. See the [Arm PSCI specification](https://developer.arm.com/documentation/den0022/latest/). The on, off, pending and unknown masks are decimal. It never issues CPU_ON. Only the boot CPU should report on. An offline core may still fail to start later.

The loader now uses aligned 64-bit transfers for large ranges with matching source and destination alignment. A byte loop handles different offsets, leading bytes and tails. The standalone test uses two 256 KiB buffers within its own Image, with four passes for each measurement. Timings are microseconds per MiB from the architectural counter with the data cache off. The test compares each output against known bytes. It measures the memory primitives, not total boot time.

```sh
bash lab/linux.sh qemu
bash lab/arm64.sh soc
python3 tools/bootimg.py --kind soc
python3 tools/bootimg.py --kind soc --check
bash lab/board-vm.sh soc
```

The QEMU extension can place the CPU index in Aff1. Test cases cover a different phone, duplicate CPU affinity, a memory conflict, ordinary QEMU numbering in Aff0, missing cores and all eight expected Aff1 IDs. The reference VM uses Cortex-A76 for all cores. It cannot establish the speed or power behavior of the heterogeneous Snapdragon cores.

### Pixel timings · run 20

The processor masks matched QEMU, with 1 running and 254 off. PSCI version 65537 means 1.1. The board check took 3,488 ms. The following are separate measurements with the MMU and data cache off.

| Per MiB | Pixel 4 XL | Local QEMU TCG |
| --- | ---: | ---: |
| Reference byte copy | 565,074 µs | 4,744 µs |
| Aligned word copy | 30,076 µs | 225 µs |
| Word fill | 1,268 µs | 139 µs |
| Comparison errors | 0 | 0 |

The aligned path was 18.8 times as fast as the reference copy on the phone in this sample. The timed interval excludes Google’s bootloader, decompressing the image, tree checks and XNU startup.
