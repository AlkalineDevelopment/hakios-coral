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
# Names of functions in iOS's own libraries that the SDK does not list.
for tbd in CoreGPS libPCITransport libTelephonyUtilDynamic; do
    git -C "$common" show "$COMMON_SHA:components/location/tbd/$tbd.tbd" > "$work/display/$tbd.tbd"
done
# iOS's side of the cameras, as HakiOS has it for this very iPhone model.
for file in components/camera/src/{camera_device.c,camera_isp.c,camera_isp.h,inject_capture.c,inject_camera_app.c} userland/userland/src/board/camera.h; do
    mkdir -p "$work/display/common/$(dirname "$file")"
    git -C "$common" show "$COMMON_SHA:$file" > "$work/display/common/$file"
done
camera="$work/display/common/components/camera/src"
(cd "$work/display/common" && git apply --no-index "$repo/user/camera.patch")
# The sensors' own colours, from the phone's vendor partition. Without cameras the library sleeps.
tuning=()
if [[ ${CORAL_CAMERA:-0} == 1 ]]; then
    mkdir "$work/display/private"
    python3 -B tools/camera_tuning.py "$lab/private/google/vendor-image/camera" "$work/display/private/coral_tuning.h"
    tuning+=(-DCORAL_TUNING "-I$work/display/private")
    # The pictures on the GPU. Needs Xcode's Metal Toolchain: xcodebuild -downloadComponent MetalToolchain
    xcrun -sdk iphoneos metal -std=ios-metal2.4 -target air64-apple-ios16.5 -O2 -Wall -Werror -c user/camera.metal -o "$work/display/private/camera.air"
    xcrun -sdk iphoneos metallib "$work/display/private/camera.air" -o "$work/display/private/camera.metallib"
    python3 -B tools/metallib_header.py "$work/display/private/camera.metallib" "$work/display/private/camera_metallib.h" camera_metallib
    tuning+=(-DCORAL_CAMERA_GPU -fobjc-arc "-I$camera" -framework Metal -framework Foundation -framework VideoToolbox user/camera_gpu.m user/transfer.c)
    tuning+=(user/silence.c user/film.c user/moment.c)
fi
# The slider and the switch of Auto-Brightness, for the kernel's backlight.
light="$work/display/inject_brightness.c"
git -C "$common" show "$COMMON_SHA:components/brightness/inject_brightness.c" > "$light"
[[ $(shasum -a 256 "$light" | cut -d' ' -f1) == 3543859fe5b34e23ceb7f695451105f90ee0a80b7be27d6df0fc49bd4e38151a ]]
(cd "$work/display" && git apply --no-index "$repo/user/brightness.patch")
xcrun --sdk macosx clang -Wall -Wextra -Werror -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
    -Dsysctlbyname=fake_sysctl -framework Foundation -lobjc "$light" tests/brightness.m -o "$work/display/test-brightness"
"$work/display/test-brightness" 2>/dev/null
if [[ ${CORAL_WD_TRIAL:-0} == 1 ]]; then
    [[ ${CORAL_DATA:-0} == 1 && ${CORAL_DATA_INIT:-0} == 0 ]] || exit 2
    (cd "$work/display" && git apply --no-index "$repo/user/display-idle.patch")
fi
flags=(-Wall -Wextra -Werror -O2 -fblocks -fvisibility=hidden -DCORAL_DISPLAY_COMPONENT -Idrivers)
# Which brightness iOS asks for and sets, in phone-usb log. Many lines: for one test
if [[ ${CORAL_BRIGHTNESS_LOG:-0} == 1 ]]; then flags+=(-DCORAL_BRIGHTNESS_LOG=1); fi
if [[ ${CORAL_WD_TRIAL:-0} == 1 ]]; then flags+=(-DCORAL_WD_TRIAL); fi
for mode in WIDE NARROW MISMATCH; do
    xcrun --sdk macosx clang "${flags[@]}" -DCORAL_DISPLAY_TEST "-D$mode" \
        -fsanitize=address,undefined -fno-sanitize-recover=all -framework Foundation -framework CoreFoundation \
        -lobjc "$src" tests/display.m -o "$work/display/test-$mode"
    "$work/display/test-$mode"
done
lock=()
if [[ ${CORAL_LOCK:-0} == 1 ]]; then
    [[ ${CORAL_DATA:-0} == 1 ]] || { echo "Lock screen libraries require Pixel Data" >&2; exit 2; }
    lock+=(--lock)
    python3 -B tests/test_inject.py -v
fi
component() {
    local name=$1 out="$work/root/$1" sym
    shift
    xcrun --sdk iphoneos clang "${flags[@]}" -target arm64e-apple-ios16.5 -dynamiclib \
        -Wl,-fixup_chains -install_name "/private/preboot/$name" "$@" -o "$out"
    sym=${name#libcoral-}
    codesign --sign - --timestamp=none --identifier "org.hakios.coral.${sym%.dylib}" "$out"
    chmod 0555 "$out"
    codesign --verify --strict "$out"
    [[ $(xcrun lipo -archs "$out") == arm64e ]]
    xcrun dyld_info -inits "$out" > "$work/display/inits"
    python3 -B tools/inject.py ${lock[@]+"${lock[@]}"} --initializers "$name" > "$work/display/expected"
    while read -r sym; do grep -F "$sym" "$work/display/inits"; done < "$work/display/expected"
}
python3 -B tools/inject.py ${lock[@]+"${lock[@]}"} --libraries > "$work/display/list"
while read -r library; do
    case $library in
        libcoral-display.dylib)
            # All SpringBoard code shares one library. See tools/inject.py.
            sources=(-framework CoreFoundation -lobjc "$src" "$light")
            if [[ ${CORAL_DATA:-0} == 1 ]]; then sources+=(user/launch.m -framework Foundation); fi
            if [[ ${CORAL_LOCK:-0} == 1 ]]; then sources+=(user/springboard.m user/motion_fix.c user/dictation.m); fi
            component "$library" "${sources[@]}"
            if [[ ${CORAL_DATA:-0} == 1 ]]; then grep -F '_coral_launch_start' "$work/display/inits"; fi
            if [[ ${CORAL_LOCK:-0} == 1 ]]; then grep -F '_coral_lock_start' "$work/display/inits"; grep -F '_coral_motion_fix' "$work/display/inits"; grep -F '_coral_dictation_start' "$work/display/inits"; fi ;;
        libcoral-edr.dylib) component "$library" "-DCORAL_CAMERA_LOG=${CORAL_CAMERA_LOG:-0}" -framework CoreFoundation -framework IOKit -lobjc user/edr.c user/sensors.c "$light" ;;
        libcoral-location.dylib) component "$library" -framework CoreFoundation user/location.c "$work/display/CoreGPS.tbd" ;;
        libcoral-gnss.dylib)
            component "$library" -std=c++17 -lc++ user/gnss.cpp "$work/display/libPCITransport.tbd" "$work/display/libTelephonyUtilDynamic.tbd" ;;
        libcoral-network.dylib) component "$library" -framework CoreFoundation user/network.c ;;
        libcoral-bluetooth.dylib) component "$library" -framework CoreFoundation -framework IOKit user/bluetooth.c ;;
        libcoral-capture.dylib)
            component "$library" ${tuning[@]+"${tuning[@]}"} "-DCORAL_CAMERA_LOG=${CORAL_CAMERA_LOG:-0}" -Iuser -DHAKIOS_IOS27 -Wno-missing-field-initializers -Wno-deprecated-declarations -framework CoreFoundation -framework CoreMedia -framework CoreVideo -framework IOSurface -lobjc \
                -framework VideoToolbox user/venus_vt.c \
                user/capture.c "$camera/inject_capture.c" "$camera/camera_device.c" "$camera/camera_isp.c" ;;
        libcoral-video.dylib|libcoral-media.dylib)
            component "$library" "-DCORAL_CAMERA_LOG=${CORAL_CAMERA_LOG:-0}" -framework CoreFoundation -framework CoreMedia -framework CoreVideo -framework VideoToolbox user/venus_vt.c user/listen.c ;;
        libcoral-viewfinder.dylib)
            component "$library" "-DCORAL_CAMERA_LOG=${CORAL_CAMERA_LOG:-0}" -framework CoreFoundation -lobjc "$camera/inject_camera_app.c" user/viewfinder.c user/apps.c user/dictation.m ;;
        libcoral-apps.dylib) component "$library" -framework CoreFoundation -lobjc user/apps.c user/dictation.m ;;
        libcoral-light.dylib) component "$library" -framework CoreFoundation -lobjc "$light" user/dictation.m ;;
        libcoral-wallpaper.dylib)
            component "$library" -framework Foundation -framework QuartzCore -framework CoreGraphics -lobjc user/wallpaper.m ;;
        libcoral-poster.dylib) component "$library" -framework CoreFoundation -lobjc user/poster.c ;;
        *) echo "No build rule for $library" >&2; exit 2 ;;
    esac
done < "$work/display/list"
# The audio server's plug-in: a bundle beside the libraries, not put into anybody.
if [[ ${CORAL_AUDIO:-0} == 1 ]]; then
    for file in components/audio/audio_plugin.{c,plist} userland/userland/src/board/audio.h; do
        mkdir -p "$work/display/common/$(dirname "$file")"
        git -C "$common" show "$COMMON_SHA:$file" > "$work/display/common/$file"
    done
    audio="$work/display/common/components/audio"
    mkdir "$work/root/HakiosAudio.driver"
    xcrun --sdk iphoneos clang "${flags[@]}" -DHAKIOS_IOS27 -Iuser "-I$audio" -target arm64e-apple-ios16.5 -bundle -Wl,-fixup_chains \
        -framework CoreFoundation user/audio.c -o "$work/root/HakiosAudio.driver/HakiosAudio"
    cp "$audio/audio_plugin.plist" "$work/root/HakiosAudio.driver/Info.plist"
    codesign --sign - --timestamp=none --identifier com.hakios.audio "$work/root/HakiosAudio.driver/HakiosAudio"
    codesign --verify --strict "$work/root/HakiosAudio.driver/HakiosAudio"
    chmod 0755 "$work/root/HakiosAudio.driver"
    chmod 0555 "$work/root/HakiosAudio.driver/HakiosAudio"
    chmod 0444 "$work/root/HakiosAudio.driver/Info.plist"
fi
