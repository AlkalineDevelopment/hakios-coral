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
