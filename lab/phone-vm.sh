#!/usr/bin/env bash
# Run the physical ARM64 Image under a local QEMU compiled by qemu-coral.sh.
# No USB, network or host disk is attached to the guest.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
name=${CORAL_CONTAINER:-coral-xnu}
kind=xnu
fixture=none
if [[ ${1:-} == resident ]]; then
    kind=resident
    fixture=system
    shift
    set -- --resident resident.img "$@"
elif [[ ${1:-} == smp[248] || ${1:-} == prime || ${1:-} == system ]]; then
    kind=$1
    fixture=$1
    shift
elif [[ ${1:-} == buttons ]]; then
    kind=buttons
    shift
    fixture=${1:-keys}
    case "$fixture" in
        keys|idle|denied) if [[ $# -gt 0 ]]; then shift; fi ;;
        *) echo 'Choose keys, idle or denied' >&2; exit 2 ;;
    esac
elif [[ ${1:-} == input ]]; then
    kind=input
    shift
    fixture=${1:-swipe}
    case "$fixture" in
        swipe|tap|quiet|lost|other) if [[ $# -gt 0 ]]; then shift; fi ;;
        *) echo 'Choose swipe, tap, quiet, lost or other' >&2; exit 2 ;;
    esac
elif [[ ${1:-} == ftm5 ]]; then
    kind=ftm5
    shift
    fixture=${1:-ftm5}
    case "$fixture" in
        ftm5|other|conflict|stale|slot1|fault|stall|silent) if [[ $# -gt 0 ]]; then shift; fi ;;
        *) echo 'Choose ftm5, other, conflict, stale, slot1, fault, stall or silent' >&2; exit 2 ;;
    esac
elif [[ ${1:-} == se4 ]]; then
    kind=se4
    shift
    fixture=${1:-se4}
    case "$fixture" in
        se4|halted|busy|wrong|foreign|mux) if [[ $# -gt 0 ]]; then shift; fi ;;
        *) echo 'Choose se4, halted, busy, wrong, foreign or mux' >&2; exit 2 ;;
    esac
fi
out="$lab/artifacts/$kind"
image="$out/Image.audited"
suffix=""
if [[ "$kind" != xnu ]]; then suffix="-$fixture"; fi
tree="$lab/private/google/coral10-fixture.dtb"
frame="$lab/artifacts/virt/xnu.png"
if [[ $kind == smp[248] ]]; then frame="$lab/artifacts/virt${kind#smp}/xnu.png"; fi
if [[ $kind == prime || $kind == system || $kind == resident ]]; then frame="$lab/artifacts/v$kind/xnu.png"; fi
expected=$(ffmpeg -v error -i "$frame" -f rawvideo -pix_fmt bgra pipe:1 | shasum -a 256 | cut -d' ' -f1)
cmp "$image" "$out/Image"
wd=$(docker exec "$name" mktemp -d /tmp/coral-test.XXXXXX)
[[ "$wd" == /tmp/coral-test.?????? ]]
trap 'docker exec "$name" rm -rf -- "$wd"' EXIT
if [[ $kind == resident ]]; then
    docker cp tools/resident.py "$name:$wd/"
    docker cp "$lab/artifacts/resident.img" "$name:$wd/"
    suffix=-resident
fi
for f in tools/{inputs,handoff,boot_xnu,pixel_vm}.py "$image" "$out/symbols.txt" "$tree"; do
    docker cp "$f" "$name:$wd/"
done
rc=0
docker exec -w "$wd" -e "CORAL_HOLD=${CORAL_HOLD:-45}" "$name" python3 pixel_vm.py Image.audited coral10-fixture.dtb "$expected" frame.bgra --fixture "$fixture" "$@" \
    | tee "$lab/logs/pixel-vm$suffix.log" || rc=$?
if docker exec "$name" test -f "$wd/frame.bgra"; then
    docker cp "$name:$wd/frame.bgra" "$out/frame$suffix.bgra"
    ffmpeg -v error -y -f rawvideo -pixel_format bgra -video_size 1440x3040 -i "$out/frame$suffix.bgra" \
        -frames:v 1 "$out/vm$suffix.png"
fi
exit "$rc"
