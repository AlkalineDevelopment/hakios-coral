#!/usr/bin/env bash
# Build a private 4 MiB stage, or 16 MiB with the Metal plug-in.
# Startup includes restore data from the local firmware.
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
build=${2:-24B156}
case "$build" in 24B119|24B156) ;; *) exit 2 ;; esac
fw="$lab/${CORAL_IOS:-private/apple/$build}"
out="$fw/test"
cpus=${3:-4}
[[ ${CORAL_REBUILT:-0} == 0 || ($mode == dsu-startup && $build == 24B156) ]]
case "$cpus" in 4|8) ;; *) exit 2 ;; esac
mkdir -p "$out"
work=$(mktemp -d "$out/build.XXXXXX")
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/root/"{sbin,flash,dev,Cryptexes/{OS,App},etc,tmp,private/var}
if [[ $(uname -s) == Darwin ]]; then
    PATH="$(brew --prefix llvm)/bin:$(brew --prefix python@3.12)/libexec/bin:$PATH"
fi
q="$common/tools/qemu-init"
flags=(-Wall -Wextra -Werror -I"$q" -I"$common/include" -I"$work")
if [[ ${CORAL_REBUILT:-0} == 1 ]]; then flags+=(-DCORAL_REBUILT); fi
case ${CORAL_DISPLAY:-0} in
    0) ;;
    1)
        [[ $mode == dsu-startup && $build == 24B156 && $cpus == 8 &&
           ${CORAL_SETUP_DONE:-0} == 1 && ${CORAL_BAR_LOG:-0} == 1 &&
           ${CORAL_ACTIVE_CLOCKS:-0} == 1 && ${CORAL_QUEUE_TEST:-0} == 1 &&
           ${CORAL_CURRENT_VAR:-0} == 0 && ${CORAL_MIGRATION_SEED:-0} == 0 ]] ||
            { echo "Display completion requires the fresh 24B156 phone trace" >&2; exit 2; }
        bash lab/display.sh "$work"
        flags+=(-DCORAL_DISPLAY)
        lock=()
        case ${CORAL_LOCK:-0} in
            0) ;;
            1) [[ ${CORAL_DATA:-0} == 1 ]] || { echo "CORAL_LOCK requires Pixel Data" >&2; exit 2; }
               lock+=(--lock) ;;
            *) echo "CORAL_LOCK must be 0 or 1" >&2; exit 2 ;;
        esac
        python3 -B tools/inject.py ${lock[@]+"${lock[@]}"} --header "$work/coral_inject.h" ;;
    *) echo "CORAL_DISPLAY must be 0 or 1" >&2; exit 2 ;;
esac
sources=(user/stage.c user/volumes.c "$q/text.c")
if [[ $mode == vmstat || $mode == vmstat-ram ]]; then
    flags+=(-DCORAL_VMSTAT)
    sources+=(user/vmstat.c)
    python3 tools/ios_checks.py "$fw/mounted" "$work/ios_files.h" --build "$build" --vmstat
else
    checks=()
    if [[ -n ${CORAL_REWRITE:-} ]]; then
        [[ $mode == dsu-startup && $build == 24B156 && ${CORAL_DATA:-0} == 1 ]] || exit 2
        # Written by lab/ramkernel.sh together with the table in the kernel.
        flags+=(-DCORAL_REWRITE); checks=(--rewrite "$out/rewrite.json")
    fi
    python3 tools/ios_checks.py "$fw/mounted" "$work/ios_files.h" --build "$build" ${checks[@]+"${checks[@]}"}
fi
if [[ $mode == trace || $mode == boot || $mode == vmstat ]]; then
    flags+=("-DCORAL_GUEST_CPUS=$cpus")
fi
case "$mode" in
    dsu)
        [[ $build == 24B156 && $cpus == 8 ]]
        flags+=(-DCORAL_DSU -DCORAL_MOUNT_ONLY -DCORAL_HOLD=25)
        if [[ ${CORAL_BENCH:-0} == 1 ]]; then
            flags+=(-DCORAL_BENCH)
            sources+=(user/bench.c)
        fi
        sources+=(user/surface.c) ;;
    trace|mount|monitor|vmstat|vmstat-ram)
        flags+=(-DCORAL_MOUNT_ONLY)
        if [[ $mode == mount || $mode == monitor || $mode == vmstat-ram ]]; then
            hold=${CORAL_HOLD:-45}
            case "$hold" in 25|45) ;; *) echo "Expected a 25 or 45 second display" >&2; exit 2 ;; esac
            if [[ $mode == monitor ]]; then
                [[ $cpus == 8 ]] || { echo "Monitor requires eight CPU slots" >&2; exit 2; }
                hold=75
                flags+=(-DCORAL_MONITOR)
                sources+=(user/monitor.c)
            fi
            flags+=(-DCORAL_SPARSE "-DCORAL_HOLD=$hold")
            sources+=(user/surface.c)
        fi ;;
    boot|startup|vtrace|dsu-startup)
        flags+=(-DCORAL_FULL_DISK)
        if [[ $mode != boot ]]; then
            if [[ $mode == vtrace ]]; then flags+=(-DCORAL_VM_TRACE); fi
            [[ $build == 24B156 && $cpus == 8 ]] || { echo "Startup requires 24B156 and eight CPUs" >&2; exit 2; }
            flags+=(-DCORAL_RAM_STARTUP)
            if [[ $mode == dsu-startup ]]; then
                # Hold only on a failed first stage. A successful launchd
                # handoff never returns to the diagnostic display.
                flags+=(-DCORAL_DSU -DCORAL_HOLD=25)
                if [[ ${CORAL_DATA:-0} == 1 ]]; then
                    [[ ${CORAL_NATIVE:-0} == 1 && ${CORAL_DISPLAY:-0} == 1 &&
                       ${CORAL_QUEUE_TEST:-0} == 1 && ${CORAL_POWERLOG_OFF:-0} == 1 ]]
                    flags+=(-DCORAL_DATA)
                fi
                if [[ ${CORAL_ACTIVE_CLOCKS:-0} == 1 ]]; then flags+=(-DCORAL_ACTIVE_CLOCKS); fi
                case ${CORAL_GPU:-0} in
                    0) ;;
                    1) [[ ${CORAL_DATA:-0} == 1 ]] || { echo "Metal requires Pixel Data" >&2; exit 2; }
                       flags+=(-DCORAL_GPU)
                       if [[ ${CORAL_METAL_FALLBACK:-0} == 1 ]]; then flags+=(-DCORAL_METAL_FALLBACK); fi
                       python3 -B tools/metal_bundle.py "$lab/artifacts/metal/HakiosMetal.bundle" \
                           --compare "$lab/artifacts/metal/manifest.json"
                       cp -Rp "$lab/artifacts/metal/HakiosMetal.bundle" "$work/root/" ;;
                    *) echo "CORAL_GPU must be 0 or 1" >&2; exit 2 ;;
                esac
                if [[ ${CORAL_AUDIO:-0} == 1 ]]; then flags+=(-DCORAL_AUDIO); fi
                options=()
                case ${CORAL_SETUP_DONE:-0} in
                    0) ;;
                    1) flags+=(-DCORAL_SETUP_DONE); options+=(--setup-done) ;;
                    *) echo "CORAL_SETUP_DONE must be 0 or 1" >&2; exit 2 ;;
                esac
                case ${CORAL_CURRENT_VAR:-0} in
                    0) ;;
                    1) flags+=(-DCORAL_CURRENT_VAR) ;;
                    *) echo "CORAL_CURRENT_VAR must be 0 or 1" >&2; exit 2 ;;
                esac
                case ${CORAL_MIGRATION_SEED:-0} in
                    0) ;;
                    1) [[ ${CORAL_CURRENT_VAR:-0} == 1 && ${CORAL_BAR_LOG:-0} == 1 ]] || exit 2
                       flags+=(-DCORAL_MIGRATION_SEED) ;;
                    *) exit 2 ;;
                esac
                case ${CORAL_POWERLOG_OFF:-0} in
                    0) ;;
                    1) [[ ${CORAL_DISPLAY:-0} == 1 ]] || exit 2
                       flags+=(-DCORAL_POWERLOG_OFF); options+=(--powerlog-off) ;;
                    *) exit 2 ;;
                esac
                if [[ ${CORAL_WD_TRIAL:-0} == 1 ]]; then
                    [[ ${CORAL_DATA:-0} == 1 && ${CORAL_DATA_INIT:-0} == 0 &&
                       ${CORAL_ACTIVE_CLOCKS:-0} == 1 && ${CORAL_BAR_LOG:-0} == 1 ]] || exit 2
                    flags+=(-DCORAL_WD_TRIAL); options+=(--watchdog-trial)
                fi
                if [[ ${CORAL_LOCK:-0} == 1 ]]; then
                    [[ ${CORAL_DISPLAY:-0} == 1 && ${CORAL_DATA:-0} == 1 ]] || exit 2
                    flags+=(-DCORAL_LOCK); options+=(--lock)
                fi
                python3 -B tools/pixel_startup.py "$fw/mounted/root" "$work/pixel_startup.inc" \
                    ${options[@]+"${options[@]}"}
            else
                flags+=(-DCORAL_SPARSE -DCORAL_HOLD=6)
            fi
            sources+=(user/surface.c)
            git -C "$common" diff --exit-code HEAD -- fs/apfs
            (
                if [[ $(uname -s) == Darwin ]]; then
                    ssl=$(brew --prefix openssl@3)
                    export CPATH="$ssl/include${CPATH:+:$CPATH}"
                    export LIBRARY_PATH="$ssl/lib${LIBRARY_PATH:+:$LIBRARY_PATH}"
                    export TOOL_CFLAGS=-D_DARWIN_C_SOURCE
                fi
                bash "$common/tools/apfs/build-tool.sh" "$work/apfs-tool"
            )
            python3 -B tools/var_template.py "$work/apfs-tool" "$out/system.apfs" \
                "$fw/mounted/root" "$work/var_template.inc"
            # ios_checks verified the mounted system's ProductBuildVersion.
            if [[ $mode != dsu-startup || ${CORAL_CURRENT_VAR:-0} == 1 ]]; then
                python3 - "$build" "$mode" "${CORAL_MIGRATION_SEED:-0}" > "$work/var_version.inc" <<'PYTHON'
import plistlib, sys
build, mode, seed = sys.argv[1:]
prefs = {"LastSystemVersion": build}
if seed == "1" and mode == "dsu-startup" and build == "24B156":
    prefs["DMLastMigrationResults"] = {"success": True, "buildVersion": build}
version = plistlib.dumps(prefs, fmt=plistlib.FMT_BINARY)
print(",".join(map(str, version)))
PYTHON
            fi
        fi
        # The stage becomes /private/preboot. Mobile services must be able
        # to traverse it to reach the libraries on the two read-only mounts.
        chmod 755 "$work/root" "$work/root/Cryptexes" "$work/root/Cryptexes/"{OS,App}
        python3 - > "$work/persona.inc" <<'PYTHON'
import plistlib
manifest = {"UsePersonaManifestVersion": 1, "UsePersonaGenerationID": 1, "UserPersonaDictionary": {}}
print(",".join(map(str, plistlib.dumps(manifest, fmt=plistlib.FMT_BINARY))))
PYTHON
        ;;
    *) echo "Usage: $0 [trace|mount|monitor|vmstat|vmstat-ram|boot|startup|vtrace|dsu|dsu-startup] [24B119|24B156] [4|8]" >&2; exit 2 ;;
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
if [[ $mode == monitor ]]; then
    clang "${flags[@]}" -target arm64-apple-ios16.5 -O2 -ffreestanding -fno-builtin -fno-stack-protector \
        -c user/pages.c -o "$work/pages.o"
    ld64.lld -arch arm64 -platform_version 2 16.5 16.5 -e _start -dead_strip \
        -no_adhoc_codesign -no_fixup_chains -o "$work/pages" "$work/pages.o" "$work/text.c.o"
    python3 "$common/kernel/host/llvm/place-kernel.py" --program "$work/pages" "$work/root/sbin/coral-pages" >/dev/null
    chmod 755 "$work/root/sbin/coral-pages"
fi
bytes=4194304
slack=()
if [[ ${CORAL_GPU:-0} == 1 ]]; then
    # The builder leaves 256 free blocks. Ask for as many as fill 16 MiB.
    bytes=16777216
    python3 "$common/tools/apfs/mkapfs.py" -o "$work/size.apfs" Root="$work/root"
    used=$(($(wc -c < "$work/size.apfs")/4096-256))
    rm "$work/size.apfs"
    ((used+256<=bytes/4096)) || { echo "The Metal plug-in does not fit the stage" >&2; exit 1; }
    slack=(--slack $((bytes/4096-used)))
fi
python3 "$common/tools/apfs/mkapfs.py" -o "$work/stage.apfs" ${slack[@]+"${slack[@]}"} Root="$work/root"
[[ $(wc -c < "$work/stage.apfs") -eq $bytes ]] || { echo "The first stage must be exactly $bytes bytes" >&2; exit 1; }
if [[ ${CORAL_GPU:-0} == 1 ]]; then
    python3 -B tools/metal_bundle.py "$work/stage.apfs" --apfs "$common/tools/apfs/apfs.py" \
        --compare "$lab/artifacts/metal/manifest.json"
fi
if [[ ${CORAL_DISPLAY:-0} == 1 ]]; then
    while read -r library; do
        python3 -B "$common/tools/apfs/apfs.py" cat "$work/stage.apfs" "/$library" | cmp - "$work/root/$library"
    done < "$work/display/list"
    [[ $(find "$work/root" -name '*.dylib' | wc -l) -eq $(wc -l < "$work/display/list") ]]
fi
mv "$work/stage.apfs" "$out/$mode-stage.apfs"
