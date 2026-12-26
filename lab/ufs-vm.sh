#!/usr/bin/env bash
# CI-style tests use only an ephemeral, read-only, synthetic storage fixture.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
name=${CORAL_CONTAINER:-coral-xnu}
kind=${1:-registers}
[[ "$kind" == registers || "$kind" == gpt ]]
out="$lab/artifacts/$kind"
cmp "$out/Image" "$out/Image.audited"
wd=$(docker exec "$name" mktemp -d /tmp/ufs-test.XXXXXX)
[[ "$wd" == /tmp/ufs-test.?????? ]]
trap 'docker exec "$name" rm -rf -- "$wd"' EXIT
for f in tools/{inputs,handoff,ufs_vm}.py tests/ufs_entry.S tests/disk.py "$out/"{Image.audited,symbols.txt} \
    "$lab/private/google/"{coral10,flame11}-fixture.dtb; do
    docker cp "$f" "$name:$wd/"
done
docker exec -w "$wd" "$name" sh -ec 'clang -c ufs_entry.S -o entry.o; llvm-objcopy -O binary entry.o ufs_entry'
rc=0
docker exec -w "$wd" "$name" python3 -u ufs_vm.py "$kind" "${@:2}" | tee "$lab/logs/ufs-vm-$kind.log" || rc=$?
if docker exec "$name" test -f "$wd/frame.bgra"; then
    docker cp "$name:$wd/frame.bgra" "$out/frame.bgra"
    ffmpeg -v error -y -f rawvideo -video_size 1440x3040 -pixel_format bgra -i "$out/frame.bgra" \
        -frames:v 1 "$out/vm.png"
fi
exit "$rc"
