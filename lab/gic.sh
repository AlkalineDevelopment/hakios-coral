#!/usr/bin/env bash
# Compile the patched interrupt controller with the upstream Linux fake kernel.
set -euo pipefail
cd "$(dirname "$0")/.."
# shellcheck source=lab/sources.env
. lab/sources.env
name=${CORAL_CONTAINER:-coral-xnu}
[[ $(docker exec "$name" git -C /lab/common rev-parse HEAD) == "$COMMON_SHA" ]]
wd=$(docker exec "$name" mktemp -d /tmp/coral-gic.XXXXXX)
[[ "$wd" == /tmp/coral-gic.?????? ]]
trap 'docker exec "$name" rm -rf -- "$wd"' EXIT
docker cp patches/0002-read-virtual-timer-intid.patch "$name:$wd/gic.patch"
docker cp tests/timer.c "$name:$wd/timer.c"
docker exec -i -w "$wd" "$name" bash -eu <<'CHECK'
set -o pipefail
git -C /lab/common archive HEAD workbench/fakekernel workbench/gic_v3_irq_test.c arch/arm64/kernel/gic_v3_irq.c | tar -xf -
git apply gic.patch
# Inject the extra device-tree property into the test double only.
python3 - <<'PY'
from pathlib import Path
p = Path("workbench/gic_v3_irq_test.c")
s = p.read_text()
hook = 'if (strcmp(name, "reg") == 0) {'
assert s.count(hook) == 1
s = s.replace(hook, '''
    if (strcmp(name, "virtual-timer-intid") == 0 && test_size) {
        *value = &test_ppi;
        *size = test_size;
        return kSuccess;
    }
    ''' + hook)
p.write_text(s)
PY
gcc -O2 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -pthread -fsanitize=address,undefined \
    -fno-sanitize-recover=all -Iworkbench/fakekernel timer.c workbench/fakekernel/fakekernel.c -o timer
for scenario in $(./timer); do ./timer "$scenario"; done
for value in 0 15 16 19 27 31 32 255 4294967295; do ./timer "$value" 4; done
for size in 1 2 3 8; do ./timer 19 "$size"; done
CHECK
