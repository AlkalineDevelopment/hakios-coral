#!/usr/bin/env bash
# Host builds only. No emulation, device contact or DSU installation.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
a=$lab/artifacts
export CORAL_SETUP_DONE=0 CORAL_CURRENT_VAR=0 CORAL_QUEUE_TEST=0 CORAL_ACTIVE_CLOCKS=0 CORAL_BAR_LOG=0
export CORAL_MIGRATION_SEED=0 CORAL_DISPLAY=0 CORAL_POWERLOG_OFF=0
export CORAL_BENCH=0 CORAL_NATIVE=0 CORAL_DATA=0 CORAL_DATA_INIT=0 CORAL_WD_TRIAL=0 CORAL_LOCK=0
# The one build switch for iOS's screen. CORAL_SCREEN=native restores 1440 x 3040 at 3.
export CORAL_SCREEN=${CORAL_SCREEN:-iphone}
case $CORAL_SCREEN in iphone|native) ;; *) echo "CORAL_SCREEN must be iphone or native" >&2; exit 2 ;; esac
# UFS link: 0 leaves it alone, 1 reads it, 2 may also raise one lane to two.
link=${CORAL_UFS_LINK:-}
# 1 is for the disk of tools/rebuild_disk.py with its 16 GiB Data volume. The
# speed patch and the apps are on that disk, so nothing is changed at boot.
export CORAL_REBUILT=${CORAL_REBUILT:-0}
case $CORAL_REBUILT in
    0) export CORAL_IOS=private/apple/24B156 ;;
    1) export CORAL_IOS=private/apple/24B156/rebuilt
       case ${1:-} in data-init|data-trace|data-no-watchdog) ;; *) echo "CORAL_REBUILT needs a data profile" >&2; exit 2 ;; esac ;;
    *) echo "CORAL_REBUILT must be 0 or 1" >&2; exit 2 ;;
esac
# Empty means no rewrite table at all. 0 and 1 build the same kernel.
export CORAL_REWRITE=
# Adreno 640: 1 starts it before the disks and names the Metal plug-in if its
# own test passes. 0 builds the kernel without the driver. Data profiles only.
gpu=${CORAL_GPU:-}
case "${1:-read}" in
    data-init|data-trace|data-emulate|data-no-watchdog)
        kind=dsu-startup; CORAL_SETUP_DONE=1; CORAL_ACTIVE_CLOCKS=1; CORAL_QUEUE_TEST=1
        CORAL_BAR_LOG=1; CORAL_POWERLOG_OFF=1; CORAL_DISPLAY=1; CORAL_NATIVE=1; CORAL_DATA=1
        CORAL_LOCK=1; link=${link:-2}
        if [[ $CORAL_REBUILT == 0 ]]; then CORAL_REWRITE=1; fi
        if [[ $1 == data-emulate ]]; then CORAL_REWRITE=0; fi
        gpu=${gpu:-1}
        if [[ $1 == data-init ]]; then CORAL_DATA_INIT=1; fi
        if [[ $1 == data-no-watchdog ]]; then CORAL_WD_TRIAL=1; fi ;;
    read) kind=dsu ;;
    bench) kind=dsu; CORAL_BENCH=1; CORAL_NATIVE=1 ;;
    startup) kind=dsu-startup ;;
    setup-done) kind=dsu-startup; CORAL_SETUP_DONE=1 ;;
    setup-current) kind=dsu-startup; CORAL_SETUP_DONE=1; CORAL_CURRENT_VAR=1 ;;
    queue-test) kind=dsu-startup; CORAL_SETUP_DONE=1; CORAL_CURRENT_VAR=1; CORAL_QUEUE_TEST=1 ;;
    native-trace|powerlog-trace|display-trace|mi9-trace|current-trace|performance-trace|performance-fresh|performance|clocks)
        kind=dsu-startup; CORAL_SETUP_DONE=1; CORAL_ACTIVE_CLOCKS=1
        if [[ $1 == native-trace ]]; then CORAL_NATIVE=1; fi
        if [[ $1 == powerlog-trace || $1 == native-trace ]]; then CORAL_POWERLOG_OFF=1; fi
        if [[ $1 == display-trace || $CORAL_POWERLOG_OFF == 1 ]]; then CORAL_DISPLAY=1; CORAL_BAR_LOG=1; fi
        if [[ $1 == performance-trace || $1 == current-trace ]]; then CORAL_BAR_LOG=1; fi
        if [[ $1 == performance || $1 == clocks || $1 == current-trace ]]; then CORAL_CURRENT_VAR=1; fi
        if [[ $1 == mi9-trace ]]; then CORAL_CURRENT_VAR=1; CORAL_BAR_LOG=1; CORAL_MIGRATION_SEED=1; fi
        if [[ $1 != clocks ]]; then CORAL_QUEUE_TEST=1; fi ;;
    *) echo "Usage: $0 [read|bench|startup|setup-done|setup-current|queue-test|clocks|performance|performance-fresh|performance-trace|display-trace|powerlog-trace|native-trace|current-trace|mi9-trace|data-init|data-trace|data-emulate|data-no-watchdog]" >&2; exit 2 ;;
esac
[[ $# -le 1 ]] || exit 2
export CORAL_GPU=${gpu:-0}
[[ $CORAL_GPU == 0 || ($CORAL_GPU == 1 && $CORAL_DATA == 1) ]] ||
    { echo "CORAL_GPU must be 0, or 1 with a data profile" >&2; exit 2; }
# 1 starts the sensor processor with the firmware of the phone's vendor partition.
# CORAL_SENSOR_LOG=1 beside it shows what iOS's motion code logs, for a diagnosis.
export CORAL_SENSOR_LOG=${CORAL_SENSOR_LOG:-0}
export CORAL_SENSORS=${CORAL_SENSORS:-0}
[[ $CORAL_SENSORS == 0 || ($CORAL_SENSORS == 1 && $CORAL_GPU == 1) ]] ||
    { echo "CORAL_SENSORS must be 0, or 1 with CORAL_GPU=1" >&2; exit 2; }
export CORAL_UFS_LINK=${link:-0}
# 1 lets a phone with broken Metal go on in software. Off: it stops and says why.
export CORAL_METAL_FALLBACK=${CORAL_METAL_FALLBACK:-0}
# 1 shows frame rate, GPU and RAM speed in the place of the notch. Data profiles only.
export CORAL_METER=${CORAL_METER:-0}
[[ $CORAL_METER == 0 || ($CORAL_METER == 1 && $CORAL_DATA == 1) ]] ||
    { echo "CORAL_METER must be 0, or 1 with a data profile" >&2; exit 2; }
# 1 answers on USB: anyone with the cable can read the kernel log and restart the phone.
export CORAL_USB=${CORAL_USB:-0}
[[ $CORAL_USB == 0 || ($CORAL_USB == 1 && $CORAL_DATA == 1) ]] ||
    { echo "CORAL_USB must be 0, or 1 with a data profile" >&2; exit 2; }
# 1 builds in the modem's and the Wi-Fi's driver. It starts only when asked over USB.
export CORAL_RADIO=${CORAL_RADIO:-0}
[[ $CORAL_RADIO == 0 || ($CORAL_RADIO == 1 && $CORAL_SENSORS == 1 && $CORAL_USB == 1) ]] ||
    { echo "CORAL_RADIO must be 0, or 1 with the sensors and USB" >&2; exit 2; }
# The panel's refresh, 90 or 60.
export CORAL_HZ=${CORAL_HZ:-90}
[[ $CORAL_HZ == 60 || $CORAL_HZ == 90 ]] || { echo "CORAL_HZ must be 60 or 90" >&2; exit 2; }
# 1 builds in the audio DSP's driver and firmware. It starts only when phone-usb asks for it.
export CORAL_AUDIO=${CORAL_AUDIO:-0}
[[ $CORAL_AUDIO == 0 || ($CORAL_AUDIO == 1 && $CORAL_USB == 1) ]] ||
    { echo "CORAL_AUDIO must be 0, or 1 with CORAL_USB=1" >&2; exit 2; }
# 1 builds in what turns the cameras on for their names. The same: only when asked.
export CORAL_CAMERA=${CORAL_CAMERA:-0}
[[ $CORAL_CAMERA == 0 || ($CORAL_CAMERA == 1 && $CORAL_USB == 1) ]] ||
    { echo "CORAL_CAMERA must be 0, or 1 with CORAL_USB=1" >&2; exit 2; }
# 1 builds in the video hardware's driver and firmware. It is on only while something uses it.
export CORAL_VIDEO=${CORAL_VIDEO:-0}
[[ $CORAL_VIDEO == 0 || ($CORAL_VIDEO == 1 && $CORAL_USB == 1) ]] ||
    { echo "CORAL_VIDEO must be 0, or 1 with CORAL_USB=1" >&2; exit 2; }
# 1 builds in what asks the amplifiers, the microphones' chip and the USB-C port who is there.
export CORAL_CHIPS=${CORAL_CHIPS:-0}
[[ $CORAL_CHIPS == 0 || ($CORAL_CHIPS == 1 && $CORAL_USB == 1) ]] ||
    { echo "CORAL_CHIPS must be 0, or 1 with CORAL_USB=1" >&2; exit 2; }
[[ $CORAL_UFS_LINK == [012] ]] || { echo "CORAL_UFS_LINK must be 0, 1 or 2" >&2; exit 2; }
if [[ $(uname -s) == Darwin ]]; then
    PATH="$(brew --prefix python@3.12)/libexec/bin:$PATH"
fi
# The host tests do not depend on each other. All run at once and all must pass.
tests=$(mktemp -d "$lab/tests.XXXXXX")
trap 'rm -rf "$tests"' EXIT
suites=(storage dsu sensors ram)
if [[ $kind == dsu-startup ]]; then suites+=(pixel_startup screen); fi
if [[ $CORAL_AUDIO == 1 || $CORAL_CAMERA == 1 || $CORAL_CHIPS == 1 ]]; then suites+=(media); fi
if [[ $CORAL_GPU == 1 ]]; then suites+=(gpu metal); fi
if [[ $CORAL_DATA == 1 ]]; then
    clang -std=c11 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
        -DCORAL_UFS_DRIVER=1 -DCORAL_DSU=1 -Idrivers -Iloader tests/data_bounds.c loader/request.c \
        -o "$a/test-data-bounds"
    "$a/test-data-bounds"
    # With HAKIOS set the synthetic cache test cannot skip itself.
    suites+=(rewrite)
fi
runs=()
for suite in "${suites[@]}"; do
    HAKIOS=${HAKIOS:-"$lab/hakios-dev"} python3 -B "tests/test_$suite.py" -v > "$tests/$suite" 2>&1 &
    runs+=($!)
done
failed=0
for i in "${!suites[@]}"; do
    if ! wait "${runs[i]}"; then failed=1; echo "FAILED tests/test_${suites[i]}.py"; fi
    cat "$tests/${suites[i]}"
done
[[ $failed == 0 ]]
bash lab/ramkernel.sh dsu
if [[ $CORAL_GPU == 1 ]]; then
    bash lab/metal.sh build
fi
bash lab/ios-stage.sh "$kind" 24B156 8
bash lab/arm64.sh "$kind"
python3 -B tools/bootimg.py --kind "$kind"
bash lab/verify.sh "$kind"
cmp "$a/$kind/Image" "$a/$kind/Image.audited"
(
    cd "$lab"
    kernel=artifacts/xnu-dsu
    if [[ $CORAL_BENCH == 1 ]]; then kernel=artifacts/xnu-bench; fi
    shasum -a 256 "$kernel" "artifacts/$kind/Image.audited" "artifacts/$kind/coral-$kind.img" \
        "${CORAL_IOS:-private/apple/24B156}/test/$kind-stage.apfs" > "artifacts/$kind/verified.sha256"
    shasum -a 256 -c "artifacts/$kind/verified.sha256"
)
