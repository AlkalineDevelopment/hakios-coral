#!/usr/bin/env bash
# Read-only iPhone12,1 disk on the local TCG guest. No USB or network.
set -euo pipefail
umask 077
repo=$(cd "$(dirname "$0")/.." && pwd -P)
cd "$repo"
# shellcheck source=lab/sources.env
. lab/sources.env
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
common=${HAKIOS:-"$lab/hakios-dev"}
mode=${1:-trace}
build=${2:-24B119}
cpus=${3:-4}
case "$build" in 24B119|24B156) ;; *) exit 2 ;; esac
case "$cpus" in 4|8) ;; *) exit 2 ;; esac
case "$mode" in trace|boot) ;; *) echo "Usage: $0 [trace|boot] [24B119|24B156] [4|8]" >&2; exit 2 ;; esac
case "$lab" in *" "*|*,*) echo 'Use a CORAL_LAB path without commas or spaces' >&2; exit 2;; esac
out="$lab/private/apple/$build/test"
[[ $(git -C "$common" rev-parse HEAD) == "$COMMON_SHA" ]]
git -C "$common" diff --exit-code HEAD -- arch/arm64/boot tools/qemu-kernel.sh
[[ -s $out/identity.bin && -s $out/system.apfs ]]
export TMPDIR=/tmp QEMU_MEMORY=6G QEMU_ACCEL=tcg,tb-size=384
PATH="$(brew --prefix llvm)/bin:$(brew --prefix python@3.12)/libexec/bin:$PATH"
python3 -B tools/coral_profile.py "$common" guest "$out/guest_defconfig"
bash lab/ios-stage.sh "$mode" "$build" "$cpus"
qargs="-nic none"
until='panic\(|CORAL STAGE ERROR|CORAL VOLUMES FAILED'
extra=()
log="$out/$mode-$cpus.log"
if [[ $mode == trace ]]; then
    export QEMU_CPU=max,pauth=on
    seconds=120
    printf 'virtio_blk_handle_read\nvirtio_blk_handle_write\n' > "$out/reads.events"
    qargs+=" -trace events=$out/reads.events,file=$out/reads-$cpus.trace"
    until+='|CORAL VOLUMES PASS'
else
    # Match the Coral fixture's 48-bit VA and lack of hardware PAC.
    # Allow extra time for XNU's software instruction emulation.
    export QEMU_CPU=cortex-a76
    seconds=300
    # This kernel has no DriverKit daemon support. Keep its default exclusion too.
    extra+=(--boot-args exec_deny=PerfPowerServices,driverkitd)
    extra+=(--screen "$out/launchd-$cpus.png")
fi
cd "$common"
bash tools/qemu-kernel.sh --cpus "$cpus" --seconds "$seconds" --no-devices --qemu "$qargs" \
    --ramdisk "$out/$mode-stage.apfs" --defconfig "$out/guest_defconfig" --until "$until" --log "$log" \
    --identity "$out/identity.bin" --disk "$out/system.apfs" ${extra[@]+"${extra[@]}"} \
    "$lab/artifacts/xnu-coral-mac"
cd "$repo"
python3 tools/ios_log.py "$log" "$mode" "$build" "$cpus"
if [[ $mode == trace ]]; then
    bash lab/ios-stage.sh mount "$build"
    python3 tools/ios_sparse.py "$out/system.apfs" "$out/mount-stage.apfs" \
        "$out/coral-system.img" "$out/reads-$cpus.trace"
    echo "Private RAM disk built at $out/coral-system.img"
fi
