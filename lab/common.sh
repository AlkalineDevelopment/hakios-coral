#!/usr/bin/env bash
# Build HakiOS from an external checkout. All results live outside the sources.
set -euo pipefail
umask 077
repo=$(cd "$(dirname "$0")/.." && pwd -P)
# shellcheck source=lab/sources.env
. "$repo/lab/sources.env"
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
src=${HAKIOS:-"$lab/hakios-dev"}
out=$lab/artifacts
mkdir -p "$lab/logs" "$out"
case "$src" in *" "*) echo "Use a HAKIOS path without spaces for XNU makefiles" >&2; exit 1;; esac
if [[ ${1:-} == fetch ]]; then
    if [[ ! -e $src ]]; then
        git init -q "$src"
        git -C "$src" remote add origin "$COMMON_URL"
        git -C "$src" fetch --no-tags origin "$COMMON_SHA"
        git -C "$src" switch --detach FETCH_HEAD
    fi
fi
if [[ $(git -C "$src" rev-parse HEAD) != "$COMMON_SHA" ]]; then
    echo "Expected pinned HakiOS $COMMON_SHA at $src" >&2
    exit 1
fi
export HAKIOS_DEVICES="$repo"
export XNU_SRC="${XNU_SRC:-$lab/xnu-coral}"
kernel="$out/xnu-coral-mac"
cd "$src"
case "${1:-}" in
    fetch) git status -sb ;;
    check)
        tools/boards.py check
        tools/gen_headers.py
        grep -q '\.name = "coral"' build/boards/board_table.h
        tools/boards.py show coral
        ;;
    kernel)
        PATH="$(brew --prefix python@3.12)/libexec/bin:$PATH"
        scripts/setup-macos.sh --check
        export JOBS=${JOBS:-6}
        kernel/build.sh "-j$JOBS" 2>&1 | tee "$lab/logs/coral-mac-kernel.log"
        grep -q '\.name = "coral"' "$XNU_SRC-deps/boards/board_table.h"
        cp -L "$XNU_SRC/BUILD/obj/mach.development.bcm2837" "$kernel"
        shasum -a 256 "$kernel"
        ;;
    root|smoke)
        PATH="$(brew --prefix llvm)/bin:$(brew --prefix python@3.12)/libexec/bin:$PATH"
        export XNU_CLANG_DIR="$lab/clangbin"
        mkdir -p "$XNU_CLANG_DIR"
        for t in clang ld64.lld; do ln -sfn "$(command -v "$t")" "$XNU_CLANG_DIR/$t"; done
        tools/qemu-root.sh "$out/root-mac.img"
        [[ $1 == smoke ]] || exit 0
        log="$lab/logs/coral-mac-virt.log"
        # Keep QEMU's Unix socket path short on macOS.
        export TMPDIR=/tmp QEMU_MEMORY=6G QEMU_ACCEL=tcg,tb-size=384 QEMU_CPU=cortex-a76
        bash tools/qemu-kernel.sh --seconds 120 --ramdisk "$out/root-mac.img" --boot-args rd=md0 \
            --until 'a shell on the console' --type 'ps\nrun /sbin/launchd echo CORAL-CHILD-OK\nvm\n' \
            --screen "$out/coral-mac-virt.png" --log "$log" "$kernel"
        tr -d '\r' < "$log" > "$log.txt"
        grep -E '^ +1 +0 +0 +launchd' "$log.txt"
        grep -x CORAL-CHILD-OK "$log.txt"
        grep -E '^run: pid [0-9]+ exited with 0$' "$log.txt"
        if grep -q 'panic(' "$log.txt"; then exit 1; fi
        ;;
    *) echo "Usage: $0 fetch|check|kernel|root|smoke" >&2; exit 2 ;;
esac
