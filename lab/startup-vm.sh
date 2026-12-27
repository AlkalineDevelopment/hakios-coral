#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Timed A76 startup with the resident read-only disk. No attached USB or network.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
name=${CORAL_CONTAINER:-coral-xnu}
art="$lab/artifacts"
disk="$art/startup.img"
tree="$lab/private/google/coral10-fixture.dtb"
mkdir -p "$lab/logs"
case ${1:-serial} in
    serial)
        python3 -B tools/startup_vm.py "$art/vstartup/Image" "$tree" "$disk" \
            "$lab/logs/startup.log" "$art/vstartup/frame.bgra"
        ;;
    pixel|pixel-reset)
        out="$art/startup"
        options=(--pixel)
        if [[ $1 == pixel-reset ]]; then options+=(--inspect-reset); fi
        cmp "$out/Image" "$out/Image.audited"
        wd=$(docker exec "$name" mktemp -d /tmp/coral-boot.XXXXXX)
        [[ $wd == /tmp/coral-boot.?????? ]]
        trap 'docker exec "$name" rm -rf -- "$wd"' EXIT
        for file in tools/{startup_vm,inputs,handoff,boot_xnu,pixel_vm,resident}.py \
            "$out/Image.audited" "$out/symbols.txt" "$tree" "$disk"; do
            docker cp "$file" "$name:$wd/"
        done
        docker exec -w "$wd" "$name" python3 -B startup_vm.py Image.audited \
            coral10-fixture.dtb startup.img unused.log frame.bgra "${options[@]}" | tee "$lab/logs/startup-phone.log"
        docker cp "$name:$wd/frame.bgra" "$out/"
        ;;
    *) echo "Usage: $0 serial|pixel|pixel-reset" >&2; exit 2 ;;
esac
