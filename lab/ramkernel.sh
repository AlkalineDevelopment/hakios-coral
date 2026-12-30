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
if [[ ${1:-ram} == vtrace ]]; then
    work="$lab/hakios-vtrace"
fi
# The first trace worktree was built on top of 0012. Keep it a valid
# prefix when appending changes shared with the phone.
patches=()
for patch in "$repo"/patches/*.patch; do
    # The read-through worktree already has its own fixed 5400 s timer.
    if [[ ${1:-ram} == vtrace && ${patch##*/} == 0017-phone-startup-window.patch ]]; then
        continue
    fi
    patches+=("$patch")
    if [[ ${1:-ram} == vtrace && ${patch##*/} == 0012-startup-return.patch ]]; then
        patches+=("$repo"/patches/vtrace/*.patch)
    fi
done
if [[ ! -e $work ]]; then
    git -C "$upstream" worktree add --detach "$work" "$COMMON_SHA"
fi
cd "$work"
[[ $(git rev-parse HEAD) == "$COMMON_SHA" ]]
git diff --cached --quiet HEAD --
# Later changes may touch earlier patches. Match the prepared tree against
# complete prefixes of the series before writing anything to it.
(
    tmp=$(mktemp -d "$lab/check-patches.XXXXXX")
    trap 'rm -rf "$tmp"' EXIT
    export GIT_INDEX_FILE="$tmp/index"
    git read-tree HEAD
    start=-1
    if git diff --quiet --; then start=0; fi
    for i in "${!patches[@]}"; do
        git apply --cached --whitespace=nowarn "${patches[i]}"
        if git diff --quiet --; then start=$((i+1)); fi
    done
    if ((start<0)) || [[ -n $(git ls-files --others --exclude-standard) ]]; then
        echo "Unexpected changes in dedicated RAM worktree" >&2
        exit 1
    fi
    for ((i=start; i<${#patches[@]}; ++i)); do
        git apply --whitespace=nowarn "${patches[i]}"
    done
    git diff --exit-code --
)
# Only the files that a patch of the series creates may be new.
created=$(git apply --summary "${patches[@]}" | sed -n 's/^ create mode [0-9]* //p' | sort)
if [[ $(git ls-files --others --exclude-standard | sort) != "$created" ]]; then
    echo "Unexpected files in dedicated RAM worktree" >&2
    exit 1
fi
mkdir -p "$lab/artifacts" "$lab/logs"
stage=$(mktemp -d "$lab/coral-drivers.XXXXXX")
trap 'rm -rf "$stage"' EXIT
export CORAL_DRIVERS="../${stage##*/}"
cp "$repo"/drivers/*.[ch] "$stage/"
# Keep the standalone parser and command validator identical in the
# diagnostic kernel. All other profiles build an inert entry point.
echo '#define CORAL_UFS_DRIVER 0' > "$stage/coral_ufs_profile.h"
if [[ ${1:-ram} == ufs || ${1:-ram} == dsu ]]; then
    echo '#define CORAL_UFS_DRIVER 1' > "$stage/coral_ufs_profile.h"
    cp "$repo"/loader/{request.h,gpt.h,ufs_regs.h} "$stage/"
    cp "$repo/loader/request.c" "$stage/coral_request_impl.h"
    cp "$repo/loader/gpt.c" "$stage/coral_gpt_impl.h"
fi
if [[ ${1:-ram} == dsu ]]; then
    echo '#define CORAL_DSU 1' >> "$stage/coral_ufs_profile.h"
    echo '#define CORAL_DSU_SHA2 1' >> "$stage/coral_ufs_profile.h"
    [[ ${CORAL_UFS_LINK:-0} == [012] ]] || { echo "CORAL_UFS_LINK must be 0, 1 or 2" >&2; exit 2; }
    echo "#define CORAL_UFS_LINK ${CORAL_UFS_LINK:-0}" >> "$stage/coral_ufs_profile.h"
    python3 -B "$repo/tools/dsu_trust.py" "$lab/${CORAL_IOS:-private/apple/24B156}" "$stage/coral_job_pin.h"
    python3 -B "$repo/tools/dsu_index.py" "$lab/${CORAL_IOS:-private/apple/24B156}" "$stage/coral_index.h"
    if [[ ${CORAL_NATIVE:-0} == 1 ]]; then
        echo '#define CORAL_NATIVE 1' >> "$stage/coral_ufs_profile.h"
        if [[ ${CORAL_BENCH:-0} != 1 ]]; then
            python3 -B "$repo/tools/migration_ids.py" "$lab/${CORAL_IOS:-private/apple/24B156}/mounted" \
                "$stage/coral_migration_ids.h" --manifests "$stage/coral_manifest_ids.h"
            if [[ ${CORAL_DATA:-0} == 1 ]]; then
                echo '#define CORAL_DATA 1' >> "$stage/coral_ufs_profile.h"
                if [[ ${CORAL_WD_TRIAL:-0} == 1 ]]; then
                    [[ ${CORAL_DATA_INIT:-0} == 0 && ${CORAL_ACTIVE_CLOCKS:-0} == 1 &&
                       ${CORAL_BAR_LOG:-0} == 1 ]] || exit 2
                    echo '#define CORAL_WD_TRIAL 1' >> "$stage/coral_ufs_profile.h"
                fi
                if [[ ${CORAL_DATA_INIT:-0} == 1 ]]; then
                    echo '#define CORAL_DATA_INIT 1' >> "$stage/coral_ufs_profile.h"
                fi
                if [[ -n ${CORAL_REWRITE:-} ]]; then
                    case $CORAL_REWRITE in 0|1) ;; *) echo "CORAL_REWRITE must be 0 or 1" >&2; exit 2 ;; esac
                    git -C "$upstream" diff --exit-code "$COMMON_SHA" -- arch/arm64/tools/pacstrip.c fs/apfs tools/apfs
                    echo '#define CORAL_REWRITE 1' >> "$stage/coral_ufs_profile.h"
                    python3 -B "$repo/tools/cache_rewrite.py" "$lab/${CORAL_IOS:-private/apple/24B156}" "$upstream" \
                        "$stage/coral_index.h" "$stage/coral_rewrite_data.h" "$lab/${CORAL_IOS:-private/apple/24B156}/test/rewrite.json"
                fi
                template=coral-data.tmpl
                if [[ ${CORAL_REBUILT:-0} == 1 ]]; then
                    template=new/coral-data-16g.tmpl
                    echo '#define CORAL_ROOT_PAGES 2883584u' >> "$stage/coral_ufs_profile.h"
                    echo '#define CORAL_VAR_PAGES 4194304u' >> "$stage/coral_ufs_profile.h"
                fi
                python3 -B "$repo/tools/data_template.py" "$lab/private/coral-ufs/$template" \
                    "$stage/coral_var_image.h"
            fi
        fi
    fi
    if [[ ${CORAL_BENCH:-0} == 1 ]]; then
        echo '#define CORAL_BENCH 1' >> "$stage/coral_ufs_profile.h"
        python3 -B "$repo/tools/bench_trace.py" "$lab/${CORAL_IOS:-private/apple/24B156}" \
            "${CORAL_BENCH_TRACE:-$lab/private/coral-live-35/trace54/disk.trace}" "$stage/coral_bench_data.h"
    fi
else
    echo '#define CORAL_DSU 0' >> "$stage/coral_ufs_profile.h"
fi
if [[ ${1:-ram} == startup ]]; then
    bash "$repo/lab/zstd-reader.sh" "$stage"
fi
# The GPU driver replaces adreno.c only with this switch. It needs the
# governor of the native Data profiles and this phone's own firmware.
[[ ${CORAL_GPU:-0} == [01] ]] || { echo "CORAL_GPU must be 0 or 1" >&2; exit 2; }
echo "#define CORAL_GPU ${CORAL_GPU:-0}" >> "$stage/coral_ufs_profile.h"
# 1 goes on in software when Metal fails. 0 stops with the reason on the screen.
[[ ${CORAL_METAL_FALLBACK:-0} == [01] ]] || { echo "CORAL_METAL_FALLBACK must be 0 or 1" >&2; exit 2; }
echo "#define CORAL_METAL_FALLBACK ${CORAL_METAL_FALLBACK:-0}" >> "$stage/coral_ufs_profile.h"
# Frame timing in the place of the notch.
[[ ${CORAL_METER:-0} == 0 || (${CORAL_METER} == 1 && ${1:-ram} == dsu && ${CORAL_DATA:-0} == 1) ]] ||
    { echo "CORAL_METER must be 0, or 1 with a data profile" >&2; exit 2; }
echo "#define CORAL_METER ${CORAL_METER:-0}" >> "$stage/coral_ufs_profile.h"
# A USB device for the lab: status, kernel log and restart over the cable.
[[ ${CORAL_USB:-0} == 0 || (${CORAL_USB} == 1 && ${1:-ram} == dsu && ${CORAL_DATA:-0} == 1) ]] ||
    { echo "CORAL_USB must be 0, or 1 with a data profile" >&2; exit 2; }
echo "#define CORAL_USB ${CORAL_USB:-0}" >> "$stage/coral_ufs_profile.h"
# The audio DSP, its firmware packed. It starts only when phone-usb asks for it.
[[ ${CORAL_AUDIO:-0} == 0 || (${CORAL_AUDIO} == 1 && ${CORAL_USB:-0} == 1) ]] ||
    { echo "CORAL_AUDIO must be 0, or 1 with the USB device" >&2; exit 2; }
echo "#define CORAL_AUDIO ${CORAL_AUDIO:-0}" >> "$stage/coral_ufs_profile.h"
if [[ ${CORAL_AUDIO:-0} == 1 ]]; then
    python3 -B "$repo/tools/adsp_firmware.py" "$lab/private/google/vendor-image/audio" \
        "$lab/artifacts/coral-adsp.bin" "$stage/coral_adsp_image.h"
fi
# The cameras' names, with the settings of the phone's own vendor partition.
[[ ${CORAL_CAMERA:-0} == 0 || (${CORAL_CAMERA} == 1 && ${CORAL_USB:-0} == 1) ]] ||
    { echo "CORAL_CAMERA must be 0, or 1 with the USB device" >&2; exit 2; }
echo "#define CORAL_CAMERA ${CORAL_CAMERA:-0}" >> "$stage/coral_ufs_profile.h"
if [[ ${CORAL_CAMERA:-0} == 1 ]]; then
    python3 -B "$repo/tools/camera_sensors.py" "$lab/private/google/vendor-image/camera" "$stage/coral_camera_tables.h"
fi
# The video hardware's driver, its firmware packed. It is off while nobody uses it.
[[ ${CORAL_VIDEO:-0} == 0 || (${CORAL_VIDEO} == 1 && ${CORAL_USB:-0} == 1) ]] ||
    { echo "CORAL_VIDEO must be 0, or 1 with the USB device" >&2; exit 2; }
echo "#define CORAL_VIDEO ${CORAL_VIDEO:-0}" >> "$stage/coral_ufs_profile.h"
if [[ ${CORAL_VIDEO:-0} == 1 ]]; then
    python3 -B "$repo/tools/venus_firmware.py" "$lab/private/google/vendor-image/video" \
        "$lab/artifacts/coral-venus.bin" "$stage/coral_venus_image.h"
fi
# The amplifiers', the microphones' and the port's names. Reads only.
[[ ${CORAL_CHIPS:-0} == 0 || (${CORAL_CHIPS} == 1 && ${CORAL_USB:-0} == 1) ]] ||
    { echo "CORAL_CHIPS must be 0, or 1 with the USB device" >&2; exit 2; }
echo "#define CORAL_CHIPS ${CORAL_CHIPS:-0}" >> "$stage/coral_ufs_profile.h"
if [[ ${CORAL_GPU:-0} == 1 ]]; then
    [[ ${1:-ram} == dsu && ${CORAL_NATIVE:-0} == 1 && ${CORAL_DATA:-0} == 1 &&
       ${CORAL_ACTIVE_CLOCKS:-0} == 1 && ${CORAL_BENCH:-0} == 0 ]] ||
        { echo "CORAL_GPU=1 needs one of the data profiles" >&2; exit 2; }
    python3 -B "$repo/tools/gpu_firmware.py" "$lab/private/google/gpu-fw" "$stage/coral_gpu_image.h"
fi
# The sensor processor's firmware, from the phone's own vendor partition.
[[ ${CORAL_SENSORS:-0} == 0 || (${CORAL_SENSORS} == 1 && ${CORAL_GPU:-0} == 1) ]] ||
    { echo "CORAL_SENSORS must be 0, or 1 with the GPU driver" >&2; exit 2; }
if [[ ${CORAL_SENSORS:-0} == 1 ]]; then
    python3 -B "$repo/tools/slpi_firmware.py" "$lab/private/google/vendor-image/out/firmware" \
        "$lab/private/google/vendor-image/out/etc/sensors" "$lab/artifacts/coral-slpi.bin" "$stage/coral_slpi_image.h"
else
    # The driver's file is always compiled, and does nothing without the switch.
    printf '%s\n' '#include "coral_unpack.h"' 'static const struct coral_packed_file coral_slpi_files[]={{"",0,0,0,0}};' \
        'static const uint8_t coral_slpi_image[1];' > "$stage/coral_slpi_image.h"
fi
# The modem's and the Wi-Fi's driver takes the place of HakiOS's files of the same names.
[[ ${CORAL_RADIO:-0} == 0 || (${CORAL_RADIO} == 1 && ${CORAL_SENSORS:-0} == 1 && ${CORAL_USB:-0} == 1) ]] ||
    { echo "CORAL_RADIO must be 0, or 1 with the sensors and USB" >&2; exit 2; }
echo "#define CORAL_RADIO ${CORAL_RADIO:-0}" >> "$stage/coral_ufs_profile.h"
if [[ ${CORAL_RADIO:-0} == 1 ]]; then
    radio=$(mktemp -d "$lab/coral-radio.XXXXXX")
    trap 'rm -rf "$stage" "$radio"' EXIT
    mkdir "$radio/board" "$radio/include"
    cp "$repo"/drivers/radio/*.[ch] "$radio/board/"
    cp "$repo"/drivers/radio/include/*.h "$radio/include/"
    python3 -B "$repo/tools/wlan_firmware.py" "$radio/board/coral_wlan_image.h" \
        "$lab/private/google/vendor-image/radio" "$lab/artifacts/coral-wlan.bin"
    export CORAL_RADIO_FILES="../${radio##*/}"
fi
sed '/#include "layout.h"/d' "$repo/loader/pixels.h" > "$stage/coral_glyphs.h"
export HAKIOS_DEVICES="$repo"
virtio=0
case ${1:-ram} in
    ram|ufs|dsu) cp "$repo/coral/ram.config" "$lab/ram.config"; variant=${1:-ram} ;;
    system|startup)
        sed -e 's/^CONFIG_SPARSE_IMAGE=n$/CONFIG_SPARSE_IMAGE=y/' \
            "$repo/coral/ram.config" > "$lab/ram.config"
        variant=$1 ;;
    vtrace)
        # Private copy of the board for QEMU virt only. No change to the
        # board description, worktree or kernel used for a phone Image.
        export HAKIOS_DEVICES="$stage/devices"
        mkdir -p "$HAKIOS_DEVICES/coral"
        sed -e 's/features = "buttons-pmic";/features = "virtio";/' -e '/^    buttons {/,/^    };/d' \
            "$repo/coral/board.dts" > "$HAKIOS_DEVICES/coral/board.dts"
        sed '/^    platform {/i\
    virtio { mmio = <0x0a000000>; transports = <32>; };
' "$repo/coral/soc.dtsi" > "$HAKIOS_DEVICES/coral/soc.dtsi"
        sed -e 's/^CONFIG_SPARSE_IMAGE=n$/CONFIG_SPARSE_IMAGE=y/' \
            -e 's/^CONFIG_VIRTIO_BLK=n$/CONFIG_VIRTIO_BLK=y/' \
            "$repo/coral/ram.config" > "$lab/ram.config"
        variant=$1
        virtio=1 ;;
    *) echo "Usage: $0 [ram|ufs|dsu|system|startup|vtrace]" >&2; exit 2 ;;
esac
if [[ ${CORAL_SENSORS:-0} == 1 ]]; then
    sed -i.bak 's/^CONFIG_AUDIO_DSP=n$/CONFIG_AUDIO_DSP=y/' "$lab/ram.config"
    rm "$lab/ram.config.bak"
fi
export KCONFIG_FRAGMENTS="$lab/ram.config"
export XNU_SRC="$lab/xnu-ram" XNUDEPS="$lab/xnu-ram-deps" JOBS=${JOBS:-6}
if [[ $(uname -s) == Darwin ]]; then
    PATH="$(brew --prefix python@3.12)/libexec/bin:$PATH"
fi
digest=0
if [[ ${1:-ram} == dsu ]]; then digest=1; fi
kernel/build.sh "-j$JOBS" "CORAL_DSU_SHA2=$digest" 2>&1 | tee "$lab/logs/ram-kernel.log"
[[ $(git -C "$XNU_SRC" rev-parse upstream) == ac9718fb1af618d5ce8678d0dc6e8a58f252216f ]]
grep -q '\.name = "coral"' "$XNU_SRC/bsd/dev/board/board_table.h"
cmp "$XNU_SRC/iokit/Kernel/GenericARMPE.cpp" drivers/iokit/GenericARMPE.cpp
cmp "$XNU_SRC/iokit/Kernel/MiniIOMobileFramebuffer.cpp" drivers/iokit/MiniIOMobileFramebuffer.cpp
cmp "$XNU_SRC/osfmk/arm64/loader_return.c" arch/arm64/kernel/loader_return.c
cmp "$XNU_SRC/osfmk/arm64/gic_v3_irq.c" arch/arm64/kernel/gic_v3_irq.c
for src in "$stage"/*.[ch]; do cmp "$XNU_SRC/bsd/dev/board/${src##*/}" "$src"; done
if [[ ${CORAL_RADIO:-0} == 1 ]]; then
    for src in "$radio"/board/*.[ch]; do cmp "$XNU_SRC/bsd/dev/board/${src##*/}" "$src"; done
    for src in "$radio"/include/*.h; do cmp "$XNU_SRC/bsd/sys/board/${src##*/}" "$src"; done
fi
for src in buttons.c input.c drivers.c; do cmp "$XNU_SRC/bsd/dev/board/$src" "drivers/board/$src"; done
for key in QCOM_SPMI QCOM_BUTTONS; do
    grep -qx "#define CONFIG_$key 1" "$XNU_SRC/bsd/dev/board/kconfig.h"
done
for key in QCOM_UFS ADRENO_A6XX IOKIT_MEDIA MODEM_SM7325; do
    grep -qx "#define CONFIG_$key 0" "$XNU_SRC/bsd/dev/board/kconfig.h"
done
grep -qx "#define CONFIG_VIRTIO_BLK $virtio" "$XNU_SRC/bsd/dev/board/kconfig.h"
if [[ $variant == vtrace ]]; then
    cmp "$XNU_SRC/bsd/dev/board/virtio_blk.c" drivers/board/virtio_blk.c
fi
if [[ $variant == system || $variant == startup || $variant == vtrace ]]; then
    cmp "$XNU_SRC/bsd/dev/board/sparse.c" drivers/board/sparse.c
    expected=1
else
    expected=0
fi
grep -qx "#define CONFIG_SPARSE_IMAGE $expected" "$XNU_SRC/bsd/dev/board/kconfig.h"
grep -qx "#define CONFIG_APFS_CHECK 0" "$XNU_SRC/bsd/dev/board/kconfig.h"
if [[ $variant == dsu && ${CORAL_BENCH:-0} == 1 ]]; then variant=bench; fi
cp -L "$XNU_SRC/BUILD/obj/mach.development.bcm2837" "$lab/artifacts/xnu-$variant"
shasum -a 256 "$lab/artifacts/xnu-$variant"
