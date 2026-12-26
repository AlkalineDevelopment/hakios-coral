#!/usr/bin/env bash
# Test the real HakiOS input sources against their upstream ARM64 fake kernel.
set -euo pipefail
cd "$(dirname "$0")/.."
# shellcheck source=lab/sources.env
. lab/sources.env
name=${CORAL_CONTAINER:-coral-xnu}
[[ $(docker exec "$name" git -C /lab/common rev-parse HEAD) == "$COMMON_SHA" ]]
wd=$(docker exec "$name" mktemp -d /tmp/coral-input.XXXXXX)
[[ "$wd" == /tmp/coral-input.?????? ]]
trap 'docker exec "$name" rm -rf -- "$wd"' EXIT
docker cp patches/0003-read-button-state.patch "$name:$wd/buttons.patch"
docker cp patches/0005-direct-touch.patch "$name:$wd/direct.patch"
docker cp tests/queue.c "$name:$wd/queue.c"
docker cp tests/keys.c "$name:$wd/keys.c"
docker exec -i -w "$wd" "$name" bash -eu <<'CHECK'
set -o pipefail
git -C /lab/common archive HEAD drivers/board include/board | tar -xf -
git apply buttons.patch
git apply direct.patch
mkdir sys
ln -s ../include/board sys/board
bench=/lab/common/workbench
python3 /lab/common/tools/gen_headers.py --devices "$bench/devices" --out boards hakios
python3 /lab/common/arch/arm64/boot/mkidentity.py --placeholder > identity.h
export ASAN_OPTIONS=detect_leaks=0
for test in "$bench"/{spmi_test,buttons_driver_test,input_queue_test}.c keys.c queue.c; do
    echo "== ${test##*/}"
    gcc -std=gnu11 -Wall -Wextra -Wno-unknown-pragmas -Wno-unused-parameter -O1 -pthread \
        -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all \
        -I"$bench" -I"$bench/fakekernel" -Idrivers -I. -Iboards -I/lab/common/arch/arm64/boot \
        -DIO_NDELAY=0x10 "$bench/fakekernel/fakekernel.c" "$test" -o driver
    if [[ "$test" == /* ]]; then
        names=$(./driver)
        test -n "$names"
        for scenario in $names; do timeout 30 ./driver "$scenario"; done
    else
        timeout 10 ./driver
    fi
done
CHECK
