#!/usr/bin/env bash
# Build and exercise the pinned HakiOS display component in the private stage.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
# shellcheck source=lab/sources.env
. lab/sources.env
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
common=${HAKIOS:-"$lab/hakios-dev"}
repo=$PWD
work=${1:?Expected a fresh private stage}
[[ $(uname -s) == Darwin && -d $work/root && ! -e $work/display ]]
[[ $(git -C "$common" rev-parse HEAD) == "$COMMON_SHA" ]]
mkdir "$work/display"
src="$work/display/inject_backlight.c"
git -C "$common" show "$COMMON_SHA:components/brightness/inject_backlight.c" > "$src"
# This file is identical at the pinned Cepheus and HakiOS revisions.
[[ $(shasum -a 256 "$src" | cut -d' ' -f1) == e7144c0fc952a892190fb5e2c30873404e71a8d218fc7c04e0f07e20f3930ef0 ]]
(cd "$work/display" && git apply --no-index "$repo/user/display.patch")
if [[ ${CORAL_WD_TRIAL:-0} == 1 ]]; then
    [[ ${CORAL_DATA:-0} == 1 && ${CORAL_DATA_INIT:-0} == 0 ]] || exit 2
    (cd "$work/display" && git apply --no-index "$repo/user/display-idle.patch")
fi
flags=(-Wall -Wextra -Werror -O2 -fblocks -fvisibility=hidden -DCORAL_DISPLAY_COMPONENT -Idrivers)
if [[ ${CORAL_WD_TRIAL:-0} == 1 ]]; then flags+=(-DCORAL_WD_TRIAL); fi
for mode in WIDE NARROW MISMATCH; do
    xcrun --sdk macosx clang "${flags[@]}" -DCORAL_DISPLAY_TEST "-D$mode" \
        -fsanitize=address,undefined -fno-sanitize-recover=all -framework Foundation -framework CoreFoundation \
        -lobjc "$src" tests/display.m -o "$work/display/test-$mode"
    "$work/display/test-$mode"
done
name=libcoral-display.dylib
out="$work/root/$name"
observers=()
if [[ ${CORAL_DATA:-0} == 1 ]]; then
    observers+=(user/launch.m -framework Foundation)
fi
xcrun --sdk iphoneos clang "${flags[@]}" -target arm64e-apple-ios16.5 -dynamiclib \
    -Wl,-fixup_chains -install_name "/private/preboot/$name" -framework CoreFoundation -lobjc "$src" \
    ${observers[@]+"${observers[@]}"} -o "$out"
codesign --sign - --timestamp=none --identifier org.hakios.coral.display "$out"
chmod 0555 "$out"
codesign --verify --strict "$out"
[[ $(xcrun lipo -archs "$out") == arm64e ]]
xcrun dyld_info -inits "$out" | grep -F '_backlight_init'
if [[ ${CORAL_DATA:-0} == 1 ]]; then
    xcrun dyld_info -inits "$out" | grep -F '_coral_launch_start'
fi
