#!/usr/bin/env bash
# Non-storage standalone probes. No USB, network or disk in the guest.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
name=${CORAL_CONTAINER:-coral-xnu}
kind=${1:-platform}
case "$kind" in
    platform|banks|panel) ;;
    soc)
        clang -std=gnu11 -O2 -Wall -Wextra -Werror -fno-builtin -fsanitize=address,undefined \
            -fno-sanitize-recover=all tests/bulk.c -o "$lab/artifacts/test-bulk"
        "$lab/artifacts/test-bulk"
        ;;
    touch)
        clang -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
            tests/rails.c -o "$lab/artifacts/test-rails"
        "$lab/artifacts/test-rails"
        ;;
    *) exit 2 ;;
esac
out="$lab/artifacts/$kind"
cmp "$out/Image" "$out/Image.audited"
wd=$(docker exec "$name" mktemp -d /tmp/board-test.XXXXXX)
[[ "$wd" == /tmp/board-test.?????? ]]
trap 'docker exec "$name" rm -rf -- "$wd"' EXIT
for f in tools/{inputs,handoff,board_vm}.py "$out/"{Image.audited,symbols.txt} \
    "$lab/private/google/"{coral10,flame11}-fixture.dtb; do
    docker cp "$f" "$name:$wd/"
done
docker exec -w "$wd" "$name" python3 -u board_vm.py "$kind" "${@:2}" | tee "$lab/logs/board-vm-$kind.log"
docker cp "$name:$wd/frame.bgra" "$out/frame.bgra"
ffmpeg -v error -y -f rawvideo -video_size 1440x3040 -pixel_format bgra -i "$out/frame.bgra" \
    -frames:v 1 "$out/vm.png"
