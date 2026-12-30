#!/usr/bin/env bash
# Freestanding Linux arm64 Image. No ADB, fastboot or phone operations.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
if [[ $(uname -s) == Darwin ]]; then
    PATH="$(brew --prefix llvm)/bin:$PATH"
fi
fdt="$lab/refs/dtc/libfdt"
mode=${1:-probe}
case "$mode" in
    probe|virt|virt2|virt4|virt8|vprime|prime|vsystem|system|vresident|resident|vstartup|vtrace|startup|qstartup|smp2|smp4|smp8|xnu|buttons|se4|ftm5|input|touch|soc|registers|gpt|ufs|dsu|dsu-startup|banks|panel|platform|gpu) ;;
    *) echo "Usage: $0 [probe|virt|virt2|virt4|virt8|vprime|prime|vsystem|system|vresident|resident|vstartup|vtrace|startup|qstartup|smp2|smp4|smp8|xnu|buttons|se4|ftm5|input|touch|soc|registers|gpt|ufs|dsu|dsu-startup|banks|panel|platform|gpu]" >&2; exit 2 ;;
esac
out="$lab/artifacts/$mode"
mkdir -p "$out"
python3 -c 'import sys; sys.path.insert(0, "tools"); import inputs; inputs.verify()'
flags=(--target=aarch64-none-elf -march=armv8-a -O2 -ffreestanding -fno-builtin
       -fno-stack-protector -fpie -fvisibility=hidden -mstrict-align -mgeneral-regs-only -fno-jump-tables
       -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections -Iloader/include
       -I"$fdt" -Wall -Wextra -Werror)
entry=(loader/main.c)
if [[ $mode == soc ]]; then
    entry=(loader/soc.c)
    flags+=(-DCORAL_TIMED)
elif [[ $mode == touch ]]; then
    entry=(loader/touch.c)
    flags+=(-DCORAL_TIMED)
elif [[ $mode == gpu ]]; then
    entry=(loader/gpu.c loader/gpu_nodes.c)
    flags+=(-DCORAL_TIMED)
elif [[ $mode == banks || $mode == panel ]]; then
    entry=("loader/$mode.c")
    flags+=(-DCORAL_TIMED)
elif [[ $mode == platform ]]; then
    entry=(loader/platform.c)
    flags+=(-DCORAL_TIMED)
elif [[ $mode == registers || $mode == gpt ]]; then
    entry=(loader/storage.c loader/ufshc.c)
    flags+=(-DCORAL_TIMED)
    if [[ $mode == gpt ]]; then
        entry+=(loader/gpt.c loader/media.c loader/request.c)
        flags+=(-DCORAL_GPT)
    fi
elif [[ $mode != probe ]]; then
    # shellcheck source=lab/sources.env
    . lab/sources.env
    common=${HAKIOS:-"$lab/hakios-dev"}
    boot="$common/arch/arm64/boot"
    [[ $(git -C "$common" rev-parse HEAD) == "$COMMON_SHA" ]]
    git -C "$common" diff --exit-code HEAD -- arch/arm64/boot/src arch/arm64/boot/mkpayload.py
    kernel="$lab/artifacts/xnu-ram"
    ramdisk="$lab/artifacts/coral-root.img"
    if [[ $mode == ufs ]]; then
        kernel="$lab/artifacts/xnu-ufs"
        ramdisk="$lab/artifacts/coral-ufs-root.img"
        grep -aFq 'coral_ufs_dma' "$kernel"
        grep -aFq '/dev/rcoral-gpt' "$ramdisk"
    fi
    if [[ $mode == dsu || $mode == dsu-startup ]]; then
        kernel="$lab/artifacts/xnu-dsu"
        if [[ ${CORAL_BENCH:-0} == 1 ]]; then
            [[ $mode == dsu ]]
            kernel="$lab/artifacts/xnu-bench"
            flags+=(-DCORAL_BENCH -DCORAL_ACTIVE_CLOCKS)
            grep -aFq 'coral_bench' "$kernel"
        fi
        ramdisk="$lab/${CORAL_IOS:-private/apple/24B156}/test/$mode-stage.apfs"
        grep -aFq 'rcoralsys' "$kernel"
        grep -aFq 'coral_qpool' "$kernel"
        grep -aFq '/dev/rcoralsys' "$ramdisk"
        flags+=(-DCORAL_DSU)
        if [[ ${CORAL_NATIVE:-0} == 1 ]]; then
            flags+=(-DCORAL_NATIVE)
        fi
        if [[ $mode == dsu-startup || ${CORAL_BENCH:-0} == 1 ]]; then
            grep -aFq 'coral_skin' "$kernel"
            grep -aFq 'coral_fcc' "$kernel"
            grep -aFq 'coral_lmh' "$kernel"
            grep -aFq 'coral_lmh=1' "$ramdisk"
        fi
        if [[ $mode == dsu-startup ]]; then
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
            case ${CORAL_BAR_LOG:-0} in
                0) ;;
                1) flags+=(-DCORAL_BAR_LOG); grep -aFq 'coral_bar_log' "$kernel" ;;
                *) echo "CORAL_BAR_LOG must be 0 or 1" >&2; exit 2 ;;
            esac
            case ${CORAL_REWRITE:-} in
                "") ;;
                0|1) flags+=("-DCORAL_REWRITE=$CORAL_REWRITE")
                     grep -aFq 'coral_rewrite' "$kernel"
                     grep -aFq 'kern.hakios.coral_rewrite' "$ramdisk" ;;
                *) echo "CORAL_REWRITE must be empty, 0 or 1" >&2; exit 2 ;;
            esac
            # The tree comparison and the driver only ever go together.
            if [[ ${CORAL_GPU:-0} == 1 ]]; then
                grep -aFq 'CORAL GPU READY' "$kernel"
                flags+=(-DCORAL_GPU)
            elif grep -aFq 'CORAL GPU READY' "$kernel"; then
                echo "Refusing a GPU kernel for an image without CORAL_GPU=1" >&2
                exit 1
            fi
            if [[ ${CORAL_SENSORS:-0} == 1 ]]; then
                grep -aFq 'slpi.b05' "$kernel"
                flags+=(-DCORAL_SENSORS)
                # Only to look for a fault: the motion code's own log lines (user/trace.h).
                if [[ ${CORAL_SENSOR_LOG:-0} == 1 ]]; then flags+=(-DCORAL_SENSOR_LOG); fi
            elif grep -aFq 'slpi.b05' "$kernel"; then
                echo "Refusing sensor firmware for an image without CORAL_SENSORS=1" >&2
                exit 1
            fi
            grep -aFq 'CORAL UFS RESET ON EXIT' "$kernel"
            grep -aFq 'coral_guard' "$kernel"
            grep -aFq 'CORAL STAGE exec /sbin/launchd' "$ramdisk"
            grep -aFq 'CORAL APP ALIASES 50 PASS' "$ramdisk"
            python3 -B tools/target_profile.py "$lab/${CORAL_IOS:-private/apple/24B156}/test/identity.bin" "$out/target_profile.h" \
                --stage "$ramdisk" --unit "$lab/private/coral.unit" --create-unit
            flags+=(-DCORAL_RAM_STARTUP)
            case ${CORAL_SCREEN:-iphone} in
                iphone) ;;
                native) flags+=(-DCORAL_NATIVE_SCREEN) ;;
                *) echo "CORAL_SCREEN must be iphone or native" >&2; exit 2 ;;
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
            case ${CORAL_TILES:-1} in 0) ;; 1|2) flags+=("-DCORAL_TILES=${CORAL_TILES:-1}") ;; *) echo "CORAL_TILES is 0, 1 or 2" >&2; exit 1 ;; esac
            case ${CORAL_VIDEO:-0} in
                0) if grep -aFq 'CORAL VIDEO' "$kernel"; then echo "Refusing the video hardware without CORAL_VIDEO=1" >&2; exit 1; fi ;;
                1) grep -aFq 'CORAL VIDEO' "$kernel" ;;
            esac
            case ${CORAL_CHIPS:-0} in
                0) if grep -aFq 'CORAL CHIPS' "$kernel"; then echo "Refusing chip probes without CORAL_CHIPS=1" >&2; exit 1; fi ;;
                1) grep -aFq 'CORAL CHIPS' "$kernel" ;;
            esac
            grep -aFq 'coral_metal' "$kernel"
            flags+=("-DCORAL_HZ=${CORAL_HZ:-90}")
            case ${CORAL_USB:-0} in
                0) if grep -aFq 'CORAL USB restart' "$kernel"; then echo "Refusing a USB kernel without CORAL_USB=1" >&2; exit 1; fi ;;
                1) grep -aFq 'CORAL USB restart' "$kernel"; flags+=(-DCORAL_USB) ;;
            esac
            case ${CORAL_RADIO:-0} in
                0) if grep -aFq 'IN LOW POWER, the cellular side' "$kernel"; then echo "Unexpected radio driver" >&2; exit 1; fi ;;
                1) grep -aFq 'IN LOW POWER, the cellular side' "$kernel" && grep -aFq 'wlanmdsp.mbn' "$kernel" ;;
            esac
            if [[ ${CORAL_GPU:-0} == 1 ]]; then
                # Programs besides backboardd that get a Metal device. A space would
                # end the boot argument. lab/verify.sh has the same list.
                clients=${CORAL_METAL_CLIENTS-Maps,iconservicesagent,cameracaptured,Camera}
                [[ $clients =~ ^[A-Za-z0-9_.,-]{0,128}$ ]] || { echo "Invalid CORAL_METAL_CLIENTS" >&2; exit 2; }
                flags+=(-DCORAL_GPU "-DCORAL_METAL_CLIENTS=\"$clients\"")
                grep -aFq 'CORAL METAL ON' "$ramdisk"
            elif grep -aFq 'CORAL METAL' "$ramdisk"; then
                echo "Refusing a Metal stage for an image without CORAL_GPU=1" >&2
                exit 1
            fi
        fi
    fi
    profile=${mode#v}
    if [[ $mode == vtrace || $mode == qstartup ]]; then profile=startup; fi
    if [[ $profile == system || $profile == resident || $profile == startup ]]; then
        kernel="$lab/artifacts/xnu-system"
        ramdisk="$lab/artifacts/coral-system.img"
        python3 -B tools/coral_profile.py "$common" native "$out/system_profile.h"
        flags+=(-DCORAL_SYSTEM)
    fi
    python3 -c 'import os, sys; open(sys.argv[1], "wb").write(os.urandom(256))' "$out/seed"
    rd_entry="ramdisk=$ramdisk"
    disk="$lab/artifacts/$profile.img"
    if [[ $profile == startup ]]; then
        kernel="$lab/artifacts/xnu-startup"
        if [[ $mode == vtrace ]]; then
            flags+=(-DCORAL_VM_TRACE)
            disk="$lab/artifacts/vtrace.img"
            kernel="$lab/artifacts/xnu-vtrace"
            grep -aFq 'CORAL BACKING block=' "$kernel" || { echo "Missing VM disk reader" >&2; exit 1; }
        elif grep -aFq 'CORAL BACKING block=' "$kernel"; then
            echo "Refusing a VM tracking kernel for a standalone image" >&2
            exit 1
        fi
        grep -aq 'CORAL STARTUP RESET ARMED' "$kernel" || { echo "Missing timed boot kernel" >&2; exit 1; }
        python3 -B tools/target_profile.py "$lab/${CORAL_IOS:-private/apple/24B156}/test/identity.bin" "$out/target_profile.h"
        flags+=(-DCORAL_RAM_STARTUP)
    fi
    if [[ $profile == resident || $profile == startup ]]; then
        flags+=(-DCORAL_RESIDENT)
        python3 -B tools/resident.py "$disk" "$out/resident.bin" --kernel "$kernel"
        rd_entry="rdresident=$out/resident.bin"
    elif [[ ($mode == system || $mode == vsystem) && $(wc -c < "$ramdisk") -gt 41943040 ]]; then
        python3 tools/pack_ramdisk.py "$ramdisk" "$out/rdpages.bin"
        rd_entry="rdpages=$out/rdpages.bin"
    fi
    python3 "$boot/mkpayload.py" -o "$out/payload.bin" kernel="$kernel" "$rd_entry" seed="$out/seed"
    entry=(loader/bridge.c loader/payload.c loader/adt.c loader/embed.S)
    flags+=(-I"$boot/src" -I"$out")
    case $mode in
        ufs|dsu|dsu-startup)
            flags+=(-DCORAL_PRIME -DCORAL_TIMED -DCORAL_CORES=8 -DCORAL_UFS)
            entry+=(loader/ufshc.c)
            if [[ $mode == dsu-startup && ${CORAL_GPU:-0} == 1 ]]; then entry+=(loader/gpu_nodes.c); fi ;;
        virt) flags+=(-DCORAL_VIRT) ;;
        vprime|vsystem|vresident|vstartup|vtrace) flags+=(-DCORAL_VIRT -DCORAL_PRIME -DCORAL_TIMED -DCORAL_CORES=8) ;;
        prime|system|resident|startup|qstartup) flags+=(-DCORAL_PRIME -DCORAL_TIMED -DCORAL_CORES=8) ;;
        virt[248]) flags+=(-DCORAL_VIRT "-DCORAL_CORES=${mode#virt}") ;;
        smp[248]) flags+=(-DCORAL_TIMED "-DCORAL_CORES=${mode#smp}") ;;
    esac
    if [[ $mode == vstartup || $mode == qstartup ]]; then flags+=(-DCORAL_QEMU_WINDOW); fi
    if [[ $mode == buttons ]]; then flags+=(-DCORAL_BUTTONS); fi
    if [[ $mode == se4 ]]; then flags+=(-DCORAL_FTS=1); fi
    if [[ $mode == ftm5 ]]; then flags+=(-DCORAL_FTS=2); fi
    if [[ $mode == input ]]; then flags+=(-DCORAL_FTS=3); fi
fi
objects=()
for src in loader/start.S "${entry[@]}" loader/{layout.c,marker.c,string.c} "$fdt"/{fdt.c,fdt_ro.c,fdt_check.c}; do
    obj="$out/$(basename "${src%.*}").o"
    clang "${flags[@]}" -c "$src" -o "$obj"
    objects+=("$obj")
done
llvm-readelf -r "${objects[@]}" > "$out/relocations.txt"
if grep -E "R_AARCH64_(ABS|.*GOT)" "$out/relocations.txt" | grep -vE "^0+10 .* R_AARCH64_ABS64 +0+ image_end \+ 0$"; then
    echo "absolute relocation in position-independent code" >&2
    exit 1
fi
ld.lld -nostdlib -T loader/image.ld --gc-sections --no-undefined --build-id=none \
    -Map="$out/Image.map" -o "$out/Image.elf" "${objects[@]}"
llvm-objcopy -O binary "$out/Image.elf" "$out/Image"
llvm-nm -n "$out/Image.elf" > "$out/symbols.txt"
python3 - "$out" <<'PY'
import pathlib, struct, sys
out = pathlib.Path(sys.argv[1])
image = (out / "Image").read_bytes()
end, = [int(line.split()[0],16) for line in (out / "symbols.txt").read_text().splitlines()
        if line.endswith(" image_end")]
if not len(image) <= end <= 0x4000000 or struct.unpack_from("<QQQ", image, 8) != (0x80000, end, 10):
    raise SystemExit("invalid Linux Image size or flags")
(out / "Image").write_bytes(image.ljust(end, b"\0"))
print("Image", end, "bytes")
PY
