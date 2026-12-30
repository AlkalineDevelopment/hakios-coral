#!/usr/bin/env bash
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
common=${HAKIOS:-"$lab/hakios-dev"}
python3 tools/inputs.py --offline
clang -std=gnu11 -O2 -Wall -Wextra -Werror -fno-builtin -fsanitize=address,undefined \
    -fno-sanitize-recover=all tests/bulk.c -o "$lab/artifacts/test-bulk"
"$lab/artifacts/test-bulk"
contact_flags=(-Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all)
if [[ $(uname -s) == Darwin ]]; then
    contact_flags+=(-DCORAL_IOHID_READBACK -framework CoreFoundation -framework IOKit)
fi
clang "${contact_flags[@]}" tests/contacts.c -o "$lab/artifacts/test-contacts"
"$lab/artifacts/test-contacts"
clang -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$common/include" tests/strokes.c -o "$lab/artifacts/test-strokes"
"$lab/artifacts/test-strokes"
python3 tests/test_map.py -v
kind=${1:-xnu}
if [[ $kind == dsu || $kind == dsu-startup ]]; then
    kernel="$lab/artifacts/xnu-dsu"
    if [[ ${CORAL_BENCH:-0} == 1 ]]; then
        [[ $kind == dsu ]]
        kernel="$lab/artifacts/xnu-bench"
    fi
    python3 -B tools/ufs_timer.py "$kernel"
    # The kernel must match the requested link profile in both directions.
    if [[ ${CORAL_UFS_LINK:-0} == 0 ]]; then
        if grep -aFq 'CORAL UFS LINK' "$kernel"; then echo "Unexpected UFS link code" >&2; exit 1; fi
    else grep -aFq 'CORAL UFS LINK' "$kernel"; fi
fi
case "$kind" in
    xnu) flags=(-DCORAL_XNU) ;;
    system|resident|startup)
        work=$(mktemp -d "$lab/verify-system.XXXXXX")
        trap 'rm -rf "$work"' EXIT
        python3 -B tools/coral_profile.py "$common" native "$work/system_profile.h"
        cmp "$work/system_profile.h" "$lab/artifacts/$kind/system_profile.h"
        flags=(-DCORAL_PRIME -DCORAL_SYSTEM -DCORAL_CORES=8 -I"$work") ;;
    dsu) flags=(-DCORAL_DSU -DCORAL_PRIME -DCORAL_CORES=8 -DCORAL_UFS)
         if [[ ${CORAL_BENCH:-0} == 1 ]]; then
             flags+=(-DCORAL_BENCH -DCORAL_ACTIVE_CLOCKS)
             stage="$lab/${CORAL_IOS:-private/apple/24B156}/test/dsu-stage.apfs"
             grep -aFq 'kern.hakios.coral_bench' "$stage"
             grep -aFq 'kern.hakios.restart_phone' "$stage"
             if grep -aFq 'CORAL STAGE exec /sbin/launchd' "$stage"; then exit 1; fi
             grep -aFq 'CORAL STARTUP RESET ARMED' "$kernel"
         fi ;;
    dsu-startup)
        work=$(mktemp -d "$lab/verify-dsu.XXXXXX")
        trap 'rm -rf "$work"' EXIT
        clang -std=c11 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
            -fno-sanitize-recover=all -I"$common/drivers/board" tests/osm.c -o "$work/osm"
        "$work/osm"
        fw="$lab/${CORAL_IOS:-private/apple/24B156}"
        python3 -B tools/target_profile.py "$fw/test/identity.bin" "$work/target_profile.h" \
            --stage "$fw/test/$kind-stage.apfs" --unit "$lab/private/coral.unit"
        cmp "$work/target_profile.h" "$lab/artifacts/$kind/target_profile.h"
        options=()
        case ${CORAL_SCREEN:-iphone} in
            iphone) ;;
            native) options+=(--native-screen) ;;
            *) echo "CORAL_SCREEN must be iphone or native" >&2; exit 2 ;;
        esac
        case ${CORAL_SETUP_DONE:-0} in
            0) ;;
            1) options+=(--setup-done) ;;
            *) echo "CORAL_SETUP_DONE must be 0 or 1" >&2; exit 2 ;;
        esac
        case ${CORAL_CURRENT_VAR:-0} in
            0) ;;
            1) options+=(--current-var) ;;
            *) echo "CORAL_CURRENT_VAR must be 0 or 1" >&2; exit 2 ;;
        esac
        case ${CORAL_MIGRATION_SEED:-0} in
            0) ;;
            1) [[ ${CORAL_CURRENT_VAR:-0} == 1 && ${CORAL_BAR_LOG:-0} == 1 ]] || exit 2
               options+=(--migration-seed) ;;
            *) exit 2 ;;
        esac
        case ${CORAL_DISPLAY:-0} in
            0) ;;
            1)
                [[ ${CORAL_BAR_LOG:-0} == 1 && ${CORAL_ACTIVE_CLOCKS:-0} == 1 && ${CORAL_QUEUE_TEST:-0} == 1 ]]
                lock=()
                case ${CORAL_LOCK:-0} in
                    0) ;;
                    1) [[ ${CORAL_DATA:-0} == 1 ]] || exit 2
                       lock+=(--lock) ;;
                    *) echo "CORAL_LOCK must be 0 or 1" >&2; exit 2 ;;
                esac
                mkdir "$work/libraries"
                python3 -B tools/inject.py ${lock[@]+"${lock[@]}"} --libraries > "$work/library-list"
                while read -r library; do
                    lib="$work/libraries/$library"
                    python3 -B "$common/tools/apfs/apfs.py" cat "$fw/test/$kind-stage.apfs" "/$library" > "$lib"
                    codesign --verify --strict "$lib"
                    python3 -B tools/inject.py ${lock[@]+"${lock[@]}"} --initializers "$library" > "$work/initializers"
                    xcrun dyld_info -inits "$lib" > "$work/inits"
                    while read -r sym; do grep -F "$sym" "$work/inits"; done < "$work/initializers"
                done < "$work/library-list"
                lib="$work/libraries/libcoral-display.dylib"
                if [[ ${CORAL_LOCK:-0} == 1 ]]; then xcrun dyld_info -inits "$lib" | grep -F '_coral_lock_start'; fi
                if [[ ${CORAL_DATA:-0} == 1 ]]; then
                    xcrun dyld_info -inits "$lib" | grep -F '_coral_launch_start'
                    grep -aFq 'kern.hakios.coral_launch' "$lib"
                    grep -aFq 'CORAL VAR ' "$fw/test/$kind-stage.apfs"
                    xcrun nm "$kernel" > "$work/coral-symbols"
                    for sym in coral_store_open coral_flow_savers coral_ulock_note coral_flow_read \
                            coral_history_page coral_history_available coral_launch_write coral_sb_reason \
                            coral_charge_read coral_cause_tags coral_charge_target \
                            coral_touch_begin coral_touch_send coral_keys_begin coral_key_change \
                            coral_keys_activity hakios_buttons_init coral_fts_init \
                            coral_emu_read ${CORAL_REWRITE:+coral_rewrite_status}; do
                        grep -q " _${sym}$" "$work/coral-symbols"
                    done
                    grep -aFq 'Coral FTM5 touchscreen' "$kernel"
                    grep -aFq 'Coral side and volume keys' "$kernel"
                fi
                options+=(--libraries "$work/libraries" ${lock[@]+"${lock[@]}"}) ;;
            *) echo "CORAL_DISPLAY must be 0 or 1" >&2; exit 2 ;;
        esac
        grep -aFq 'coral_metal' "$lab/artifacts/xnu-dsu"
        clients=${CORAL_METAL_CLIENTS-Maps,iconservicesagent,cameracaptured,Camera}
        case ${CORAL_GPU:-0} in
            0) ;;
            1)
                # The files as they are inside the finished image
                python3 -B tools/metal_bundle.py "$fw/test/$kind-stage.apfs" --apfs "$common/tools/apfs/apfs.py" \
                    --compare "$lab/artifacts/metal/manifest.json" --extract "$work/HakiosMetal.bundle"
                # Alone. In a bundle folder codesign asks for a resource seal.
                cp "$work/HakiosMetal.bundle/HakiosMetal" "$work/plugin"
                codesign --verify --strict "$work/plugin"
                [[ $(xcrun lipo -archs "$work/plugin") == arm64e ]]
                options+=(--metal "$work/HakiosMetal.bundle" --metal-clients "$clients") ;;
            *) echo "CORAL_GPU must be 0 or 1" >&2; exit 2 ;;
        esac
        case ${CORAL_POWERLOG_OFF:-0} in
            0) ;;
            1) [[ ${CORAL_DISPLAY:-0} == 1 ]] || exit 2
               options+=(--powerlog-off) ;;
            *) exit 2 ;;
        esac
        if [[ ${CORAL_WD_TRIAL:-0} == 1 ]]; then
            [[ ${CORAL_DATA:-0} == 1 && ${CORAL_DATA_INIT:-0} == 0 &&
               ${CORAL_ACTIVE_CLOCKS:-0} == 1 && ${CORAL_BAR_LOG:-0} == 1 ]] || exit 2
            grep -q ' _lookup_traverse_union$' "$work/coral-symbols"
            options+=(--watchdog-trial)
        fi
        python3 -B tools/pixel_startup.py "$fw/mounted/root" "$fw/test/$kind-stage.apfs" \
            --audit "$lab/artifacts/xnu-dsu" "$lab/artifacts/$kind/Image" \
            ${options[@]+"${options[@]}"}
        python3 -B tools/dsu_trust.py "$fw" "$work/coral_job_pin.h"
        clang++ -std=c++17 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
            -fno-sanitize-recover=all -I"$work" tests/job_cache.cpp -o "$work/job-cache"
        "$work/job-cache" "$fw/mounted/root/System/Library/xpc/launchd.plist"{,.sig}
        flags=(-DCORAL_DSU -DCORAL_PRIME -DCORAL_CORES=8 -DCORAL_UFS -DCORAL_RAM_STARTUP -I"$work")
        if [[ ${CORAL_SCREEN:-iphone} == native ]]; then flags+=(-DCORAL_NATIVE_SCREEN); fi
        if [[ ${CORAL_GPU:-0} == 1 ]]; then
            flags+=(-DCORAL_GPU "-DCORAL_METAL_CLIENTS=\"$clients\"")
        fi
        case ${CORAL_ACTIVE_CLOCKS:-0} in
            0) ;;
            1) flags+=(-DCORAL_ACTIVE_CLOCKS) ;;
            *) echo "CORAL_ACTIVE_CLOCKS must be 0 or 1" >&2; exit 2 ;;
        esac
        case ${CORAL_QUEUE_TEST:-0} in
            0) ;;
            1) flags+=(-DCORAL_QUEUE_TEST) ;;
            *) echo "CORAL_QUEUE_TEST must be 0 or 1" >&2; exit 2 ;;
        esac
        flags+=("-DCORAL_HZ=${CORAL_HZ:-90}")
        case ${CORAL_USB:-0} in
            0) if grep -aFq 'CORAL USB restart' "$kernel"; then echo "Unexpected USB device" >&2; exit 1; fi ;;
            1) grep -aFq 'CORAL USB restart' "$kernel"; flags+=(-DCORAL_USB) ;;
            *) echo "CORAL_USB must be 0 or 1" >&2; exit 2 ;;
        esac
        case ${CORAL_RADIO:-0} in
            0) if grep -aFq 'IN LOW POWER, the cellular side' "$kernel"; then echo "Unexpected radio driver" >&2; exit 1; fi ;;
            1) grep -aFq 'IN LOW POWER, the cellular side' "$kernel" && grep -aFq 'wlanmdsp.mbn' "$kernel" ;;
        esac
        case ${CORAL_GPU:-0} in
            0) if grep -aFq 'CORAL GPU READY' "$kernel"; then echo "Unexpected GPU driver" >&2; exit 1; fi ;;
            1) flags+=(-DCORAL_GPU)
               python3 -B tools/gpu_firmware.py "$lab/private/google/gpu-fw"
               python3 -B tools/gpu_kernel.py "$kernel" "$lab/private/google/gpu-fw" ;;
            *) echo "CORAL_GPU must be 0 or 1" >&2; exit 2 ;;
        esac
        case ${CORAL_AUDIO:-0} in
            0) if grep -aFq 'CORAL AUDIO' "$kernel"; then echo "Refusing an audio DSP without CORAL_AUDIO=1" >&2; exit 1; fi ;;
            1) grep -aFq 'CORAL AUDIO' "$kernel" ;;
        esac
        case ${CORAL_CAMERA:-0} in
            0) if grep -aFq 'CORAL CAMERA' "$kernel"; then echo "Refusing camera code without CORAL_CAMERA=1" >&2; exit 1; fi ;;
            1) grep -aFq 'CORAL CAMERA' "$kernel"; flags+=(-DCORAL_CAMERA)
               if [[ ${CORAL_CAMERA_LOG:-0} == 1 ]]; then flags+=(-DCORAL_CAMERA_LOG); fi ;;
        esac
        # 1, as usual: the GPU draws in tiles. 0: not. 2: in turns of eight seconds, with its sorting by tile, without, and no tiles.
        case ${CORAL_TILES:-1} in 0) ;; 1|2) flags+=("-DCORAL_TILES=${CORAL_TILES:-1}") ;; *) echo "CORAL_TILES is 0, 1 or 2" >&2; exit 1 ;; esac
        case ${CORAL_VIDEO:-0} in
            0) if grep -aFq 'CORAL VIDEO' "$kernel"; then echo "Refusing the video hardware without CORAL_VIDEO=1" >&2; exit 1; fi ;;
            1) grep -aFq 'CORAL VIDEO' "$kernel" ;;
        esac
        case ${CORAL_CHIPS:-0} in
            0) if grep -aFq 'CORAL CHIPS' "$kernel"; then echo "Refusing chip probes without CORAL_CHIPS=1" >&2; exit 1; fi ;;
            1) grep -aFq 'CORAL CHIPS' "$kernel" ;;
        esac
        case ${CORAL_BAR_LOG:-0} in
            0) ;;
            1) flags+=(-DCORAL_BAR_LOG) ;;
            *) echo "CORAL_BAR_LOG must be 0 or 1" >&2; exit 2 ;;
        esac
        if [[ -n ${CORAL_REWRITE:-} ]]; then flags+=("-DCORAL_REWRITE=$CORAL_REWRITE"); fi ;;
    ufs) flags=(-DCORAL_PRIME -DCORAL_CORES=8 -DCORAL_UFS) ;;
    prime) flags=(-DCORAL_PRIME -DCORAL_CORES=8) ;;
    smp[248]) flags=("-DCORAL_CORES=${kind#smp}") ;;
    buttons) flags=(-DCORAL_BUTTONS) ;;
    se4) flags=(-DCORAL_FTS=1) ;;
    ftm5) flags=(-DCORAL_FTS=2) ;;
    input) flags=(-DCORAL_FTS=3) ;;
    *) exit 2 ;;
esac
if [[ ${CORAL_NATIVE:-0} == 1 ]]; then
    [[ $kind == dsu || $kind == dsu-startup ]]
    flags+=(-DCORAL_NATIVE)
fi
if [[ $kind == resident || $kind == startup ]]; then flags+=(-DCORAL_RESIDENT); fi
if [[ $kind == startup ]]; then
    bash lab/zstd-reader.sh "$work"
    clang -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
        -fno-sanitize-recover=all -I"$work" tests/zstd.c -o "$work/test-zstd"
    "$work/test-zstd"
    python3 -B tools/target_profile.py "$lab/${CORAL_IOS:-private/apple/24B156}/test/identity.bin" "$work/target_profile.h"
    cmp "$work/target_profile.h" "$lab/artifacts/startup/target_profile.h"
    flags+=(-DCORAL_RAM_STARTUP)
fi
clang "${flags[@]}" -std=gnu11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$common/arch/arm64/boot/src" tests/payload.c loader/payload.c loader/adt.c -o "$lab/artifacts/test-payload-$kind"
if [[ $kind == resident || $kind == startup ]]; then
    python3 -B tools/resident.py "$lab/artifacts/$kind.img" "$work/resident.bin"
    cmp "$work/resident.bin" "$lab/artifacts/$kind/resident.bin"
    "$lab/artifacts/test-payload-$kind" "$lab/artifacts/$kind/payload.bin" "$lab/artifacts/$kind.img"
    # This second stage cannot be booted alone. Its container is checked in lab/relay.sh.
    exit 0
elif [[ $kind == system ]]; then
    "$lab/artifacts/test-payload-$kind" "$lab/artifacts/$kind/payload.bin" "$lab/artifacts/coral-system.img"
else
    "$lab/artifacts/test-payload-$kind" "$lab/artifacts/$kind/payload.bin"
fi
python3 tools/bootimg.py --kind "$kind" --check
