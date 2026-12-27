#!/usr/bin/env bash
# Fresh Mac reference run. No phone operations, board overlays or project kernel patches.
set -euo pipefail
umask 077
repo=$(cd "$(dirname "$0")/.." && pwd -P)
cd "$repo"
# shellcheck source=lab/sources.env
. lab/sources.env
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
src=${HAKIOS:-"$lab/hakios-dev"}
mode=${1:-control}
case "$mode" in
    control) releases=() ;;
    24B119|24B156) releases=("$mode") ;;
    both) releases=(24B119 24B156) ;;
    *) echo "Usage: $0 [control|24B119|24B156|both]" >&2; exit 2 ;;
esac
[[ $(uname -s) == Darwin && $(uname -m) == arm64 ]]
[[ $(git -C "$src" rev-parse HEAD) == "$COMMON_SHA" ]]
case "$lab" in /*) ;; *) echo "Use an absolute lab path" >&2; exit 2 ;; esac
case "$lab" in *" "*|*,*) echo "Use a lab path without spaces or commas" >&2; exit 2 ;; esac
mkdir -p "$lab/private"
ref=$(mktemp -d "$lab/private/refvm.XXXXXX")
printf 'Private run directory: %s\n' "$ref"
unset CORAL_DRIVERS HAKIOS_DEVICES KCONFIG_FRAGMENTS LOADER_OUT LOADER_CFLAGS \
    QEMU_BUILD_CONFIG BUILD_CONFIG QEMU_FIRMWARE QEMU_FIRMWARE_PLACES QEMU_PAYLOAD_BASE \
    QEMU_INSTANCE QEMU_QMP XNU_CLANG_DIR HAKIOS CORAL_HOLD
export TMPDIR=/tmp XNU_SRC="$ref/xnu" XNUDEPS="$ref/deps"
PATH="$(brew --prefix python@3.12)/libexec/bin:$(brew --prefix coreutils)/libexec/gnubin:$PATH"
command -v timeout >/dev/null
qemu-system-aarch64 --version > "$ref/qemu-version.txt"
git clone --local --quiet --no-checkout --no-hardlinks "$src" "$ref/common"
cd "$ref/common"
git checkout --quiet --detach "$COMMON_SHA"
git rev-parse HEAD > "$ref/upstream.txt"
kernel/build.sh "-j${JOBS:-6}" > "$ref/build.log" 2>&1 || { tail -15 "$ref/build.log"; exit 1; }
[[ $(git -C "$XNU_SRC" rev-parse upstream) == ac9718fb1af618d5ce8678d0dc6e8a58f252216f ]]
cmp "$XNU_SRC/bsd/dev/board/board_table.h" "$XNUDEPS/boards/board_table.h"
cmp "$XNU_SRC/bsd/dev/board/kconfig.h" "$XNUDEPS/boards/kconfig.h"
grep -q '2 boards (qemu-virt, redmi-note-10-je)' "$ref/build.log"
grep -q '60 of 60 symbols on' "$ref/build.log"
cp -L "$XNU_SRC/BUILD/obj/mach.development.bcm2837" "$ref/xnu-stock"
PATH="$(brew --prefix llvm)/bin:$PATH"
export XNU_CLANG_DIR="$ref/llvm"
mkdir "$XNU_CLANG_DIR"
for t in clang ld64.lld; do ln -s "$(command -v "$t")" "$XNU_CLANG_DIR/$t"; done
bash tools/qemu-root.sh "$ref/open.img" > "$ref/open-build.log" 2>&1
git diff --exit-code HEAD
echo "Upstream kernel and open root built"

# Check the same two ISAR1 fields measured by the hardware probe. This
# little ELF runs on virt alone, before any firmware or disks are added.
clang --target=aarch64-none-elf -c "$repo/tests/reference_cpu.S" -o "$ref/features.o"
ld.lld -Ttext=0x40080000 -e _start "$ref/features.o" -o "$ref/features.elf"
export QEMU_MEMORY=10G QEMU_ACCEL=tcg,tb-size=384 QEMU_GIC=3
probe() {
    timeout 10 qemu-system-aarch64 -M virt,gic-version=3 -cpu "$1" -accel "$QEMU_ACCEL" \
        -m "$QEMU_MEMORY" -smp 4 -nodefaults -nic none -display none -serial stdio \
        -kernel "$ref/features.elf"
}
probe cortex-a76 > "$ref/a76.txt"
probe max,pauth=on > "$ref/max.txt"
printf 'ISAR1 address and generic fields: Cortex-A76 %s, max %s\n' "$(cat "$ref/a76.txt")" "$(cat "$ref/max.txt")"
export QEMU="$repo/tools/reference_qemu.py" HAKIOS="$ref/common"
export QEMU_CPU=cortex-a76
r="$ref/control"
mkdir "$r"
export REFERENCE_HARDWARE="$r/hardware.json" REF_SERIAL="$r/serial.log"
# Use a short, private path for the live QMP socket on macOS.
sock=$(mktemp -d /tmp/coral-qmp.XXXXXX)
export QEMU_QMP="$sock/qmp"
trap 'rmdir "$sock" 2>/dev/null || true' EXIT
# The child shell reads the paths from its inherited environment.
# shellcheck disable=SC2016
timeout 120 bash tools/qemu-kernel.sh --seconds 90 --cpus 4 --ramdisk "$ref/open.img" \
    --boot-args "rd=md0 launchd_unsecure_cache=1" --until 'a shell on the console' --type 'ps\ninput 4\ndraw\n' \
    --qmp "$QEMU_QMP" --after 3 --screen "$r/screen.png" --log "$REF_SERIAL" \
    --then 'for i in {1..160}; do
        if grep -aq "input: waiting for 4" "$REF_SERIAL"; then
            exec python3 -B tools/qemu/touch.py tap 0.5 0.5 wait 0.35 key volup
        fi
        sleep 0.1
    done
    exit 1' "$ref/xnu-stock" > "$r/host.log" 2>&1 || { tail -10 "$r/host.log"; exit 1; }
unset QEMU_QMP REF_SERIAL
python3 -B "$repo/tools/reference_result.py" "$r" control
if [[ $mode == control ]]; then exit 0; fi

# Use only the operator's local, build-matched input set. Staging outputs
# live under the new run, independent of the existing Coral tests.
run_disk() {
    local b=$1 kind=$2 base="$lab/private/apple/$1" opts status=0 root
    r="$ref/$b-$kind"
    root="$r/private/apple/$b"
    mkdir -p "$root"
    ln -s "$base/mounted" "$root/mounted"
    export REFERENCE_HARDWARE="$r/hardware.json"
    CORAL_LAB="$r" bash "$repo/lab/ios-stage.sh" "$kind" "$b" 4 > "$r/stage.log" 2>&1 \
        || { tail -10 "$r/stage.log"; exit 1; }
    printf 'virtio_blk_handle_read\nvirtio_blk_handle_write\n' > "$r/events"
    opts='panic\(|CORAL STAGE ERROR|CORAL VOLUMES FAILED'
    if [[ $kind == trace ]]; then
        export QEMU_CPU=cortex-a76
        opts+='|CORAL VOLUMES PASS'
    else
        [[ $(cat "$ref/max.txt") == P11 ]] || { echo 'Guest CPU feature mismatch' >&2; exit 1; }
        export QEMU_CPU=max,pauth=on
    fi
    bash tools/qemu-kernel.sh --seconds 900 --cpus 4 --ramdisk "$root/test/$kind-stage.apfs" \
        --boot-args rd=md0 --until "$opts" --log "$r/serial.log" --screen "$r/screen.png" \
        --identity "$base/test/identity.bin" --disk "$base/test/system.apfs" \
        --qemu "-trace events=$r/events,file=$r/disk.trace" "$ref/xnu-stock" \
        > "$r/host.log" 2>&1 || status=$?
    printf '%s\n' "$status" > "$r/runner.exit"
    local result=0
    python3 -B "$repo/tools/reference_result.py" "$r" "$kind" "$b" || result=$?
    case "$result" in
        0) ;;
        3) overall=3 ;;  # Report a reproduced startup stop after all requested builds.
        *) exit "$result" ;;
    esac
}

overall=0
for release in "${releases[@]}"; do
    python3 -B "$repo/tools/reference_result.py" "$lab/private/apple/$release" inputs "$release"
    run_disk "$release" trace
    run_disk "$release" boot
done
exit "$overall"
