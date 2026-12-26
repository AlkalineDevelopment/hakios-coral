#!/usr/bin/env bash
# Preserve the upstream checkout, patch only a dedicated worktree.
set -euo pipefail
umask 077
repo=$(cd "$(dirname "$0")/.." && pwd -P)
# shellcheck source=lab/sources.env
. "$repo/lab/sources.env"
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
case "$lab" in *" "*) echo "Use a CORAL_LAB path without spaces" >&2; exit 1;; esac
upstream=${HAKIOS:-"$lab/hakios-dev"}
work="$lab/hakios-ram"
patch="$repo/patches/0001-initialize-psci-before-single-core-reset.patch"
if [[ ! -e $work ]]; then
    git -C "$upstream" worktree add --detach "$work" "$COMMON_SHA"
fi
cd "$work"
[[ $(git rev-parse HEAD) == "$COMMON_SHA" ]]
if git diff --quiet HEAD --; then git apply "$patch"; fi
git diff --no-color --no-ext-diff --abbrev=8 HEAD -- | cmp - "$patch"
if [[ -n $(git ls-files --others --exclude-standard) ]]; then
    echo "Unexpected files in dedicated RAM worktree" >&2
    exit 1
fi
mkdir -p "$lab/artifacts" "$lab/logs"
cp "$repo/coral/ram.config" "$lab/ram.config"
export KCONFIG_FRAGMENTS="$lab/ram.config" HAKIOS_DEVICES="$repo"
export XNU_SRC="$lab/xnu-ram" XNUDEPS="$lab/xnu-ram-deps" JOBS=${JOBS:-6}
if [[ $(uname -s) == Darwin ]]; then
    PATH="$(brew --prefix python@3.12)/libexec/bin:$PATH"
fi
kernel/build.sh "-j$JOBS" 2>&1 | tee "$lab/logs/ram-kernel.log"
[[ $(git -C "$XNU_SRC" rev-parse upstream) == ac9718fb1af618d5ce8678d0dc6e8a58f252216f ]]
grep -q '\.name = "coral"' "$XNU_SRC/bsd/dev/board/board_table.h"
cmp "$XNU_SRC/iokit/Kernel/GenericARMPE.cpp" drivers/iokit/GenericARMPE.cpp
for key in QCOM_UFS ADRENO_A6XX VIRTIO_BLK SPARSE_IMAGE IOKIT_MEDIA MODEM_SM7325; do
    grep -qx "#define CONFIG_$key 0" "$XNU_SRC/bsd/dev/board/kconfig.h"
done
cp -L "$XNU_SRC/BUILD/obj/mach.development.bcm2837" "$lab/artifacts/xnu-ram"
shasum -a 256 "$lab/artifacts/xnu-ram"
