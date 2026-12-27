#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Runs inside the arm64 lab. The pinned checkout is a read-only input.
set -euo pipefail
cd "$(dirname "$0")"
src=$PWD
base=$(dirname "$src")
linux="$base/msm"
rev=6ef255005ceaae118d35fba8585de7ba1d4d5efb
if [[ ! -d $linux/.git ]]; then
    git clone --no-checkout --depth 1 --single-branch -b android-msm-coral-4.14-android13 \
        https://android.googlesource.com/kernel/msm "$linux"
fi
[[ $(git -C "$linux" rev-parse HEAD) == "$rev" ]]
[[ $(uname -m) == aarch64 ]]
# Only unpack committed files. Reuse a build directory for identical sources.
id=$(sha256sum "$0" "$src"/{floral.patch,devfreq.patch,panel.c,pixels.h,touch_bus.h} | sha256sum | cut -c1-16)
dir="$base/build-$id"
mkdir -p "$dir"
if [[ ! -f $dir/ready ]]; then
    tmp=$(mktemp -d "$dir/source.XXXXXX")
    git -C "$linux" archive "$rev" | tar -xf - -C "$tmp"
    cd "$tmp"
    git apply "$src/floral.patch" "$src/devfreq.patch"
    cp "$src/panel.c" kernel/coral_panel.c
    cp "$src/touch_bus.h" kernel/coral_touch_bus.h
    sed '/#include "layout.h"/d' "$src/pixels.h" > kernel/coral_glyphs.h
    printf '\nobj-y += coral_panel.o\n' >> kernel/Makefile
    echo "$tmp" > "$dir/ready"
fi
cd "$(cat "$dir/ready")"
export ARCH=arm64 CROSS_COMPILE_ARM32=arm-linux-gnueabi-
export CROSS_COMPILE=aarch64-linux-gnu- CLANG_TRIPLE=aarch64-linux-gnu-
export KBUILD_BUILD_USER=coral KBUILD_BUILD_HOST=ram KBUILD_BUILD_VERSION=1
export SOURCE_DATE_EPOCH=1667260800 KBUILD_BUILD_TIMESTAMP='Tue Nov 1 00:00:00 UTC 2022'
kernel_make() {
    make O="$dir/out" CC=gcc LD=ld HOSTCC=gcc HOSTCXX=g++ \
        KCFLAGS="-std=gnu11 -Wno-error=incompatible-pointer-types -Wno-error=implicit-function-declaration -Wno-error=int-conversion -Wno-error" \
        HOSTCFLAGS="-O2 -fcommon" "$@"
}
kernel_make floral_defconfig
cfg="$dir/out/.config"
for key in KEXEC USB_DWC3_MSM USB_CONFIGFS_F_FS BLK_DEV_INITRD RD_GZIP CRYPTO_USER_API_HASH CRYPTO_SHA256; do
    grep -qx "CONFIG_$key=y" "$cfg" || { echo "Missing $key" >&2; exit 1; }
done
if grep -E '^CONFIG_(SCSI_UFS.*|MMC|USB_STORAGE|USB_CONFIGFS_MASS_STORAGE|MODULES|FW_LOADER_USER_HELPER_FALLBACK)=[ym]' "$cfg"; then
    echo 'Unexpected storage or firmware support' >&2
    exit 1
fi
kernel_make -j"${JOBS:-5}" Image
cp "$dir/out/arch/arm64/boot/Image" "$base/Linux"
cp "$cfg" "$base/config"
