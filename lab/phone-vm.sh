#!/usr/bin/env bash
# Run the physical ARM64 Image under a local QEMU compiled by qemu-coral.sh.
# No USB, network or host disk is attached to the guest.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
name=${CORAL_CONTAINER:-coral-xnu}
image="$lab/artifacts/xnu/Image.audited"
tree="$lab/private/google/coral10-fixture.dtb"
frame="$lab/artifacts/virt/xnu.png"
expected=$(ffmpeg -v error -i "$frame" -f rawvideo -pix_fmt bgra pipe:1 | shasum -a 256 | cut -d' ' -f1)
cmp "$image" "$lab/artifacts/xnu/Image"
wd=$(docker exec "$name" mktemp -d /tmp/coral-test.XXXXXX)
[[ "$wd" == /tmp/coral-test.?????? ]]
trap 'docker exec "$name" rm -rf -- "$wd"' EXIT
for f in tools/{inputs,handoff,boot_xnu,pixel_vm}.py "$image" "$lab/artifacts/xnu/symbols.txt" "$tree"; do
    docker cp "$f" "$name:$wd/"
done
rc=0
docker exec -w "$wd" "$name" python3 pixel_vm.py Image.audited coral10-fixture.dtb "$expected" frame.bgra "$@" \
    | tee "$lab/logs/pixel-vm.log" || rc=$?
if docker exec "$name" test -f "$wd/frame.bgra"; then
    docker cp "$name:$wd/frame.bgra" "$lab/artifacts/xnu/frame.bgra"
    ffmpeg -v error -y -f rawvideo -pixel_format bgra -video_size 1440x3040 -i "$lab/artifacts/xnu/frame.bgra" \
        -frames:v 1 "$lab/artifacts/xnu/vm.png"
fi
exit "$rc"
