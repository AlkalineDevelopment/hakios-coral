#!/usr/bin/env bash
# Local QEMU-only hardware substitutions for exercising the physical image unchanged.
# Run in a disposable Debian ARM64 container with the matching deb-src repository.
set -euo pipefail
src=/lab/qemu-src/qemu-10.0.13+ds
mkdir -p /lab/qemu-src /lab/qemu-coral
if [[ ! -d $src ]]; then
    cd /lab/qemu-src
    if [[ -f /opt/coral-qemu/qemu_10.0.13+ds-0+deb13u1.dsc ]]; then
        dpkg-source -x /opt/coral-qemu/qemu_10.0.13+ds-0+deb13u1.dsc
    else
        apt-get source qemu=1:10.0.13+ds-0+deb13u1
    fi
fi
cd "$src"
if [[ ! -e hw/arm/virt.c.coral-base ]]; then cp hw/arm/virt.c hw/arm/virt.c.coral-base; fi
echo '25ba8b095c0999cc1e2e9b89e9e75e990c8aa74da2a54c48914f30befdc0e67c  hw/arm/virt.c.coral-base' | sha256sum -c -
python3 - <<'PY'
from pathlib import Path
s = Path("hw/arm/virt.c.coral-base").read_text()
for old,new in (
    ("{ 0x08000000, 0x00010000 }", "{ 0x17A00000, 0x00010000 }"),
    ("{ 0x080A0000, 0x00F60000 }", "{ 0x17A60000, 0x00100000 }"),
    ("{ 0x10000000, 0x2eff0000 }", "{ 0x20000000, 0x1eff0000 }"),
    ("vms->psci_conduit = QEMU_PSCI_CONDUIT_HVC;", "vms->psci_conduit = QEMU_PSCI_CONDUIT_SMC;")
):
    if s.count(old) != 1:
        raise SystemExit("QEMU source mismatch")
    s = s.replace(old, new)
# Coral puts the CPU number in Aff1, with Aff0 zero on all eight cores.
aff = "return arm_build_mp_affinity(idx, clustersz);"
if s.count(aff) != 1:
    raise SystemExit("unexpected affinity layout")
s = s.replace(aff, "return getenv(\"CORAL_TEST_AFF1\") ? ((uint64_t)idx << 8) : arm_build_mp_affinity(idx, clustersz);")
# Match the four PPI specifiers in the Pixel's timer node. Remap the unused
# secure EL2 virtual timer away from 19 too. Keep QEMU's generated DT in sync.
for irq, intid in (("S_EL1", 17), ("NS_EL1", 18), ("VIRT", 19), ("NS_EL2", 16),
                   ("S_EL2_VIRT", 27)):
    name = f"ARCH_TIMER_{irq}_IRQ"
    if s.count(name) != (1 if irq == "S_EL2_VIRT" else 3):
        raise SystemExit("unexpected timer routing")
    s = s.replace(name, str(intid))
entry = "static void create_pcie(VirtMachineState *vms)"
if s.count(entry) != 1:
    raise SystemExit("unexpected PCI entry")
s = s.replace(entry, Path("/lab/coral-pmic.inc").read_text() + "\n" + entry)
s = s.replace(entry, Path("/lab/coral-touch.inc").read_text() + "\n" + entry)
s = s.replace(entry, Path("/lab/coral-panel.inc").read_text() + "\n" + entry)
# Expose an alias of a PCI BAR for QEMU's optional UFS device. The simulator
# fixture in tests/ufs_entry.S configures PCI and starts the virtual link.
anchor = 'memory_region_add_subregion(get_system_memory(), base_mmio, mmio_alias);'
if s.count(anchor) != 1:
    raise SystemExit("unexpected PCI layout")
s = s.replace(anchor, anchor + '''
    MemoryRegion *coral_ufs = g_new0(MemoryRegion, 1);
    memory_region_init_alias(coral_ufs, OBJECT(dev), "coral-ufs",
                             mmio_reg, 0x20000000, 0x4000);
    memory_region_add_subregion_overlap(get_system_memory(), 0x01d84000, coral_ufs, 1);
    if (getenv("CORAL_TEST_PANEL")) {
        coral_panel_map(OBJECT(dev), getenv("CORAL_TEST_PANEL"));
    }
    if (getenv("CORAL_TEST_TOUCH")) {
        coral_touch_map(OBJECT(dev), getenv("CORAL_TEST_TOUCH"));
    }
    if (getenv("CORAL_TEST_PMIC")) {
        coral_add_pmic(OBJECT(dev), getenv("CORAL_TEST_PMIC"));
    }
''')
p = Path("hw/arm/virt.c")
if p.read_text() != s:
    p.write_text(s)
PY
cd /lab/qemu-coral
if [[ ! -e build.ninja ]]; then
    "$src/configure" --target-list=aarch64-softmmu --without-default-features --enable-tcg \
        --enable-fdt=system --disable-install-blobs --disable-werror --disable-docs --disable-tools
fi
ninja -j6 qemu-system-aarch64
./qemu-system-aarch64 --version
