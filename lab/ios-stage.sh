#!/usr/bin/env bash
# Make the small open stage. All firmware and build products stay in a private lab.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
# shellcheck source=lab/sources.env
. lab/sources.env
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
common=${HAKIOS:-"$lab/hakios-dev"}
[[ $(git -C "$common" rev-parse HEAD) == "$COMMON_SHA" ]]
git -C "$common" diff --exit-code HEAD -- include/board/input.h tools/qemu-init tools/apfs kernel/host/llvm/place-kernel.py
mode=${1:-trace}
build=${2:-24B119}
case "$build" in 24B119|24B156) ;; *) exit 2 ;; esac
fw="$lab/private/apple/$build"
out="$fw/test"
mkdir -p "$out"
work=$(mktemp -d "$out/build.XXXXXX")
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/root/"{sbin,flash,dev,Cryptexes/{OS,App},etc,tmp,private/var}
if [[ $(uname -s) == Darwin ]]; then
    PATH="$(brew --prefix llvm)/bin:$(brew --prefix python@3.12)/libexec/bin:$PATH"
fi
q="$common/tools/qemu-init"
flags=(-Wall -Wextra -Werror -I"$q" -I"$common/include" -I"$work")
sources=(user/stage.c "$q/text.c")
case "$mode" in
    trace|mount)
        python3 tools/ios_checks.py "$fw/mounted" "$work/ios_files.h" --build "$build"
        flags+=(-DCORAL_MOUNT_ONLY)
        sources+=(user/volumes.c)
        if [[ $mode == mount ]]; then
            flags+=(-DCORAL_SPARSE)
            sources+=(user/surface.c)
        fi ;;
    boot) ;;
    *) echo "Usage: $0 [trace|mount|boot] [24B119|24B156]" >&2; exit 2 ;;
esac
objects=()
for src in "${sources[@]}"; do
    obj="$work/$(basename "$src").o"
    clang "${flags[@]}" -target arm64-apple-ios16.5 -O2 -ffreestanding -fno-builtin \
        -fno-stack-protector -c "$src" -o "$obj"
    objects+=("$obj")
done
ld64.lld -arch arm64 -platform_version 2 16.5 16.5 -e _start -dead_strip \
    -no_adhoc_codesign -no_fixup_chains -o "$work/program" "${objects[@]}"
python3 "$common/kernel/host/llvm/place-kernel.py" --program "$work/program" "$work/root/sbin/launchd" >/dev/null
chmod 755 "$work/root/sbin/launchd"
python3 "$common/tools/apfs/mkapfs.py" -o "$work/stage.apfs" Root="$work/root"
[[ $(wc -c < "$work/stage.apfs") -eq 4194304 ]]
mv "$work/stage.apfs" "$out/$mode-stage.apfs"
