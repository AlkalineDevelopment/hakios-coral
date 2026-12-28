#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build and test an ephemeral arm64 Linux relay. No host USB or phone calls.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
name=${CORAL_CONTAINER:-coral-xnu}
base=/lab/coral-relay
src=$base/src
dest="$lab/artifacts/relay"
mode=${1:-check}
profile=resident
if [[ $mode == usb-startup ]]; then profile=startup; fi
case $mode in
    kernel|bundle|usb-image|usb-disk|usb-startup|check) ;;
    *) echo "Usage: $0 kernel|bundle|usb-image|usb-disk|usb-startup|check" >&2; exit 2 ;;
esac
mkdir -p "$dest" "$lab/logs"
docker exec "$name" mkdir -p "$src"
if [[ $mode == kernel ]]; then
    for f in relay/{kernel.sh,devfreq.patch,floral.patch,panel.c,touch_bus.h} loader/pixels.h; do
        docker cp "$f" "$name:$src/"
    done
    docker exec -e JOBS="${JOBS:-5}" "$name" bash "$src/kernel.sh" \
        2>&1 | tee "$lab/logs/relay-kernel.log"
    exit 0
fi

work=$(mktemp -d "$dest/build.XXXXXX")
trap 'rm -rf "$work"' EXIT
log="$lab/logs/relay-vm.log"
if [[ $mode != check ]]; then
    if [[ $mode == usb-disk || $mode == usb-startup ]]; then
        second="$lab/artifacts/$profile/Image"
        disk="$lab/artifacts/$profile.img"
        # The unchanged embedded Image is compared with the assembled
        # descriptor again when creating the archive.
        python3 -B tools/resident.py "$disk" "$work/descriptor"
        cmp "$work/descriptor" "$lab/artifacts/$profile/resident.bin"
    else
        second="$lab/artifacts/system/Image.audited"
        python3 -B tools/bootimg.py --kind system --check
        cmp "$second" "$lab/artifacts/system/Image"
    fi
    for f in relay/{init.c,test.S,usb.c,usb.h,test_usb.c} loader/{layout.h,layout.c}; do
        docker cp "$f" "$name:$src/"
    done
    docker exec -w "$src" "$name" bash -ec '
        opts=(-Wall -Wextra -Werror -O2 -static -s)
        gcc "${opts[@]}" -o init init.c layout.c -lfdt
        gcc "${opts[@]}" -DCORAL_USB -o init-usb init.c usb.c layout.c -lfdt
        gcc "${opts[@]}" -DCORAL_DISK -o init-disk init.c usb.c layout.c -lfdt
        gcc "${opts[@]}" -DRELAY_QEMU -o test-init init.c test_usb.c -lfdt
        gcc -nostdlib -static -Wl,-Ttext=0,--build-id=none -o test.elf test.S
        objcopy -O binary -j .text test.elf test.img'
    for f in init init-usb init-disk test-init test.img; do docker cp "$name:$src/$f" "$work/"; done
    docker cp "$name:$base/Linux" "$work/Linux"
    python3 - "$work/Linux" "$dest/Image" <<'PY'
import struct
import sys
from pathlib import Path
kernel = Path(sys.argv[1]).read_bytes()
offset, size, flags = struct.unpack_from("<QQQ", kernel, 8)
if (kernel[56:60] != b"ARM\x64" or offset != 0x80000 or flags != 10
        or not len(kernel) <= size < 64 << 20):
    raise SystemExit("Unexpected Linux image")
Path(sys.argv[2]).write_bytes(kernel.ljust(size, b"\0"))
PY
    python3 tools/relay_root.py "$work/test-init" "$work/test.img" "$dest/test.cpio.gz"
    if [[ $mode == usb-disk || $mode == usb-startup ]]; then
        python3 -B tools/relay_root.py --disk "$disk" "$work/init-disk" "$second" "$dest/initrd.gz"
    elif [[ $mode == usb-image ]]; then
        python3 tools/relay_root.py --usb-image "$work/init-usb" "$second" "$dest/initrd.gz"
    else
        python3 tools/relay_root.py "$work/init" "$second" "$dest/initrd.gz"
    fi
    python3 -B tools/bootimg.py --kind relay
fi
python3 -B tools/bootimg.py --kind relay --check
cmp "$dest/Image" "$dest/Image.audited"
if [[ $mode == usb-disk || $mode == usb-startup ]]; then
    # Reassemble the archived contents after the outer Android audit.
    python3 -B tools/relay_root.py --disk "$disk" "$work/init-disk" "$second" "$work/expected.gz"
    cmp "$work/expected.gz" "$dest/initrd.gz"
    cp "$second" "$second.audited"
fi
# Host and package checks above always run. Booting the two synthetic
# Linux fixtures is a separate, explicit experiment.
if [[ ${CORAL_RELAY_VM:-0} != 1 ]]; then
    shasum -a 256 "$dest/Image.audited"
    exit 0
fi
limit="timeout"
if command -v gtimeout >/dev/null; then limit="gtimeout"; fi
emulate() {
    "$limit" 40 qemu-system-aarch64 -M virt,gic-version=3,virtualization=on -cpu cortex-a76 \
        -m 4G -smp 1 -nodefaults -display none -nic none -no-reboot -serial stdio \
        -kernel "$dest/Image.audited" -initrd "$1" \
        -append 'earlycon=pl011,0x9000000 console=ttyAMA0 maxcpus=1 clk_ignore_unused pd_ignore_unused panic=8'
}
emulate "$dest/test.cpio.gz" > "$log" 2>&1
grep -a 'CORAL USB FRAMING AND SHA256 PASS' "$log"
grep -a 'CORAL LOAD TIMER STOPPED' "$log"
grep -a 'CORAL KEXEC FDT PASS' "$log"
# The production receiver must reject virt before touching USB or loading an image.
negative="$lab/logs/relay-wrong-board.log"
emulate "$dest/initrd.gz" > "$negative" 2>&1
grep -a 'CORAL RELAY stopped: Coral map' "$negative"
if grep -aqE 'CORAL RELAY loaded|CORAL KEXEC|Kernel panic' "$negative"; then exit 1; fi
shasum -a 256 "$dest/Image.audited"
