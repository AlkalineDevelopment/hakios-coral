#!/usr/bin/env bash
# Local QEMU-only hardware substitutions for exercising the physical image unchanged.
# Run in a disposable Debian ARM64 container with the matching deb-src repository.
set -euo pipefail
src=/lab/qemu-src/qemu-10.0.13+ds
mkdir -p /lab/qemu-src /lab/qemu-coral
if [[ ! -d $src ]]; then
    cd /lab/qemu-src
    apt-get source qemu=1:10.0.13+ds-0+deb13u1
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
