#!/usr/bin/env bash
# Two tiny static Mach-O programs, with devfs mounted by XNU and no firmware.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
# shellcheck source=lab/sources.env
. lab/sources.env
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
common=${HAKIOS:-"$lab/hakios-dev"}
[[ $(git -C "$common" rev-parse HEAD) == "$COMMON_SHA" ]]
git -C "$common" diff --exit-code HEAD -- include/board/input.h tools/qemu-init tools/apfs kernel/host/llvm/place-kernel.py
if [[ $(uname -s) == Darwin ]]; then PATH="$(brew --prefix llvm)/bin:$PATH"; fi
mkdir -p "$lab/artifacts"
work=$(mktemp -d "$lab/root.XXXXXX")
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/root/"{sbin,dev,etc,mnt,tmp}
q="$common/tools/qemu-init"
for src in user/{init,child,surface}.c "$q/text.c"; do
    clang -target arm64-apple-ios16.5 -O2 -ffreestanding -fno-builtin -fno-stack-protector \
        -Wall -Wextra -Werror -I"$q" -I"$common/include" -c "$src" -o "$work/$(basename "${src%.*}").o"
done
executable() {
    local path="$work/root/sbin/$1"
    shift
    ld64.lld -arch arm64 -platform_version 2 16.5 16.5 -e _start -dead_strip \
        -no_adhoc_codesign -no_fixup_chains -o "$work/program" "$@" "$work/text.o"
    python3 "$common/kernel/host/llvm/place-kernel.py" --program "$work/program" "$path" >/dev/null
    chmod 755 "$path"
}
executable launchd "$work/init.o" "$work/surface.o"
executable coral-check "$work/child.o"
python3 "$common/tools/apfs/mkapfs.py" -o "$work/ram.img" Root="$work/root"
mv "$work/ram.img" "$lab/artifacts/coral-root.img"
shasum -a 256 "$lab/artifacts/coral-root.img"
