# Coral UFS bring-up

For the current phone workflow see [Android-managed storage](dsu.md). The [native driver](#native-xnu-reads--run-77) reads both GPT copies before mapping the system image. The earlier standalone register and media probes below predate XNU storage access. Their VM fixtures are optional historical references.

## Controller registers

```sh
bash lab/arm64.sh registers
python3 tools/bootimg.py --kind registers
python3 tools/bootimg.py --kind registers --check
python3 tests/test_map.py -v
bash lab/linux.sh qemu
bash lab/ufs-vm.sh registers
```

Use the [direct build prerequisites](direct.md). Rebuild the local VM after updating the QEMU recipe. The probe checks the board and memory, EL1 with translation and D-cache disabled, the timer, PSCI and the active two-lane `qcom,ufshc` node at `0x01d84000`. It samples the following ten standard 32-bit registers twice, 10 ms apart. It issues no controller writes, DMA requests, or SCSI commands. Its only output is the existing splash area and a copy inside its own BSS. It requests a restart 30 seconds after rendering. An exception after the board checks also requests a reset. A hung bus can still require manual intervention.

| Register | Offset | Meaning |
| --- | --- | --- |
| CAP / VER | 00 / 08 | Capabilities and UFSHCI version |
| HCE / HCS | 34 / 30 | Host enable and device / list status |
| UTRLBA / UTRLBAU | 50 / 54 | Transfer list address, low and high words |
| UTRLRSR / UTRLDBR | 60 / 58 | Transfer list run state and pending slots |
| UTMRLRSR / UTMRLDBR | 80 / 78 | Task management list run state and pending slots |

The address and sampling set follow the Google tree and the [Coral register probe](https://github.com/tutpyhoon/ios-coral/blob/eec0042fb8710f97a2c8f0ba0f5abd82494e0986/coral/ufs_reg12.py). See the [UFSHCI register definitions](https://github.com/torvalds/linux/blob/master/include/ufs/ufshci.h). An idle result requires matching samples, a present device, an enabled host, transfer readiness, an aligned nonzero list address and empty doorbells. It does not prove that DMA works.

### What the VM checks

The local emulator aliases one PCI window over the virtual flash region at the SM8150 controller address. Only this test attaches QEMU's UFS model, with an ephemeral, read-only raw fixture as LUN 0. A separate [VM-only entry stub](../tests/ufs_entry.S) enables the PCI device, starts its link and supplies an idle queue, then gives control to the audited Image. No PCI configuration code is included in the phone build. The trace must show exactly the four expected fixture writes followed by two ordered sets of ten reads and zero requests. The disabled-controller and wrong-phone tests must show zero accesses from the probe. Memory guards around the viewport and kernel window are checked in every case. The VM cannot reproduce Qualcomm power, PHY, address translation or firmware state.

### Pixel register observation · run 06

Temporary boot of [bb30673](https://github.com/AlkalineDevelopment/hakios-coral/tree/bb306738fc41e6eb83e6f6606557d9795316fb87) on the same MP phone and Android build as the [XNU runs](hardware.md), LLVM 23.1.8, Android v2 packaging, `console=null`, no kernel or RAM filesystem. The live display read IDLE / READY, UFSHCI 3.0, enable 1, status 0x10f, transfer run 1, task run 0, both doorbells 0. The two samples agreed. The queue base was nonzero and aligned. Do not hardcode firmware buffer addresses.

* ARM64 Image SHA-256 `72b90e419783635743719a078213ba7fcd19c854f04f4e1130f38753ed567339`
* Boot container SHA-256 `0603aae841f30d6dca2ae0f85f5da8dd7eb94a67fcd23aa9253fdc520cdd0302`

As expected the phone restarted itself and ADB verified stock Android on A after 85 seconds. A separate media test is needed for GPT evidence.

[Run 09](gallery.md) repeated the run 06 container. The photo confirms CAP 0x1587031f, VER 0x300, HCE 1, HCS 0x10f, an aligned list below 4 GiB, transfer run 1, task run 0 and both doorbells clear. Boot completed at 20:19:31 UTC on December 26. Android returned on A at 20:20:57 UTC (86 seconds, 29.1 °C). The matching emulator trace recorded 20 reads and zero probe writes, then a reset after 30.1 seconds.

## Primary partition table on LUN 0

This second standalone target makes a temporary change to the host controller's transfer queue. Its only media operations are reads of the primary GPT metadata. It has no interface for issuing arbitrary CDBs and no GPT repair, filesystem mount, write, erase, sync, partition selection, reset of the controller, or link initialization. XNU remains separate.

```sh
python3 tests/test_storage.py -v
bash lab/arm64.sh gpt
python3 tools/bootimg.py --kind gpt
python3 tools/bootimg.py --kind gpt --check
bash lab/ufs-vm.sh gpt
```

### Controller ownership and write review

* After two identical samples, [media.c](../loader/media.c) requires an idle running transfer list, task management stopped, a known controller profile, no described DMA translation and an isolated, aligned region in the loader. The probe never reads or modifies the firmware's queue memory.
* The only controller stores are UTRLRSR (0x60), UTRLBA and UTRLBAU (0x50 and 0x54), and bit 0 of UTRLDBR (0x58). The probe stops the idle transfer list, points it at 32 initially empty descriptors in its own RAM, and starts it again. It submits one request at a time and checks each completion. When quiescent it restores and verifies the original list address and running state. If DMA times out, the code leaves the DMA area alone and requests a system restart after the display interval. A hung bus or bad firmware state can still need a manual restart.
* [request.c](../loader/request.c) builds and independently verifies the actual DMA inputs before each submission. It permits only LUN 0, TEST UNIT READY (one extra attempt for UNIT ATTENTION), READ CAPACITY(10) and single-block READ(10) at LBAs 1 through 5. Capacity must report 4096-byte blocks. No request can be generated from a partition name or a data address found in the GPT.
* [gpt.c](../loader/gpt.c) checks the [UEFI primary header](https://uefi.org/specs/UEFI/2.10/05_GUID_Partition_Table_Format.html), CRCs, entry bounds and count, sorted non-overlapping used ranges and nonzero, unique partition IDs. It compares the 15 slot numbers, UTF-16 names and lengths with an Android and bootloader inventory of the 128 GB lab phone. A different capacity or a changed layout can give a mismatch on a healthy disk. Only counts, sizes and flags survive the parse. No disk or partition identifiers are exported.
* The displayed hex result is zero only if both CRCs pass, all 15 entries agree and the controller list is restored. The read budget is 20 KiB of metadata. It excludes the protective MBR, backup GPT, partition contents and every other LUN.

### Test coverage

The host sanitizer tests mutate every bit of the request descriptor, command area and PRDT for each of the seven steps (31,360 changes). They cover response errors, DMA bounds, all 736 single-bit primary header corruptions, malformed lengths, table checksums, duplicate IDs and overlaps. The VM uses a sparse read-only synthetic disk. It checks the SCSI opcode, direction, length, tag and LBA, backend byte ranges, complete sequence of controller writes, framebuffer guards and reset timing. QEMU itself can read 512 bytes before PCI setup. The probe issues no LBA 0 read.

The wrong board, disabled node, DMA translation and unexpected timer cases must show no probe MMIO. A bad header CRC or displaced table must stop after the header. A bad entry CRC and a one-block change in the size of userdata produce distinct results. A short valid table reads only its declared block. The VM can check the transaction sequence and guard regions, but cannot prove physical DMA routing or firmware recovery.

### Pixel GPT observation · run 10

On December 26, 2026 the same MP handset, firmware, slot, LLVM 23.1.8, Android header and empty ramdisk as run 06 ran [920149d](https://github.com/AlkalineDevelopment/hakios-coral/tree/920149dfb05da5038dca4c52414830d082f4ab73) from RAM. The expected match appeared on the [photographed display](gallery.md).

* ARM64 Image SHA-256 `ae671875cd517357432849f760ed336351c42ca6f8cdac48c7b4b66b6874126f`
* Boot container SHA-256 `9b0d9c6ee98f7d8c8585926bdb3a47f168508e126dbcf7444862656f9860b4ec`
* LUN 0 reported a last LBA of 0x01dc37ff and 4096 bytes per block (127,833,997,312 bytes total).
* Result 0, final step 3, four commands. Both CRCs passed, 15 entries were in use, all 15 matched and queue restoration read back successfully. Steps 2 and 3 read 8192 bytes total at LBAs 1 and 2.
* The emulator's 128 GiB fixture used a longer table and one initial UNIT ATTENTION retry. All 11 VM scenarios passed. The successful case reset after 30.1 s.

The full transaction trace is available in the emulator only. The physical result is the diagnostic's own report. It does not validate the other five logical units, a persistent XNU storage driver, the backup table or filesystem contents.

Fastboot finished at 20:24:06 UTC. Android returned on slot A at 20:25:34 UTC (88 s, 29.2 °C). A fresh ADB check of the 68 by-name mappings to sd partitions across all six logical units matched the original inventory exactly. This checks the mapping, not the contents of those partitions.

## Native XNU reads · run 77

[The phone](gallery.md#native-xnu-reads-ufs--run-77) first read the primary GPT from a process in XNU. The [driver](../drivers/coral_ufs.c) uses a direct `ufs` diagnostic profile and a separate [DSU profile](dsu.md) for system reads. The upstream UEFI storage stack stays disabled. The Pixel has no resident UEFI service to answer reads after the direct handoff.

To reproduce the host checks and build, use the existing [local lab](direct.md) with the pinned HakiOS and XNU sources. Run `bash lab/phone-ufs.sh` from this checkout. The script does not contact a phone, run QEMU or require a restore image. It reuses the working kernel tree, replaces its own outputs and records hashes in `$CORAL_LAB/artifacts/ufs/verified.sha256`. Its temporary boot container is `artifacts/ufs/coral-ufs.img`. Do not flash it. A hardware hang may require a physical restart.

1. The loader verifies the live memory map, Qualcomm boot CPU, 19.2 MHz counter and storage node. Two controller observations 10 ms apart must agree. The loader reserves an aligned 16 KiB page in its own BSS below XNU RAM. Only a validated handoff includes the DMA address.
2. The [XNU port](../drivers/coral_ufs_io.h) checks the known controller version, slot count, list alignment, run state, status and both doorbells. It installs its own list only while idle. The original list is never dereferenced. In this profile the only register stores control the transfer list and ring slot zero. The Data profiles can also [change the lane count](dsu.md#ufs-lanes).
3. The root-only character device `/dev/rcoral-gpt` serves PID 1. It accepts exactly 8192 bytes at offset zero. Each of at most three rounds issues readiness, capacity and one-block reads of LBA 1 and LBA 2. From run 78 it also reads the backup header and its declared entry array for comparison. The only retry is a readiness check after UNIT ATTENTION. No caller can choose a command, LUN, partition or media address.
4. The [same request validator](../loader/request.c) as the standalone test checks the bytes read back from DMA memory before submission. The kernel verifies the phone capacity, [GPT structure, CRCs and 15 entries](../loader/gpt.c). It restores and verifies the original queue before returning a successful result. On timeout it quarantines the DMA page until reset. Any failed round stops further I/O.
5. The [open test process](../user/init.c) compares the bytes from three separate opens. The [screen](../user/surface.c) reports counts and the [temperature sampler](relay.md#reading-the-thermal-report). The [host model](../tests/ufs_port.c) exercises the same transfer code with synthetic headers, damaged descriptors, failed completions, a stuck doorbell, loss of ownership and failed restoration.

[Run 77](hardware.md#2026-12-28--run-77--native-xnu-reads-the-pixel-partition-table) established the primary read path. In [run 78](hardware.md#2026-12-28--run-78--both-gpt-copies), all three rounds agreed on both GPT copies. All 15 entries are in use and `userdata` ends on the last usable LBA. Shrinking the filesystem alone would not create a GPT entry. The [DSU storage path](dsu.md) uses the existing layout.
