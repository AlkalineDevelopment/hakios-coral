#!/usr/bin/env bash
# Host builds only. No emulation, device contact or DSU installation.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
a=$lab/artifacts
if [[ $(uname -s) == Darwin ]]; then
    PATH="$(brew --prefix python@3.12)/libexec/bin:$PATH"
fi
python3 -B tests/test_storage.py -v
python3 -B tests/test_dsu.py -v
bash lab/ramkernel.sh dsu
bash lab/ios-stage.sh dsu 24B156 8
bash lab/arm64.sh dsu
python3 -B tools/bootimg.py --kind dsu
bash lab/verify.sh dsu
cmp "$a/dsu/Image" "$a/dsu/Image.audited"
(
    cd "$lab"
    shasum -a 256 artifacts/{xnu-dsu,dsu/Image.audited,dsu/coral-dsu.img} \
        private/apple/24B156/test/dsu-stage.apfs > artifacts/dsu/verified.sha256
    shasum -a 256 -c artifacts/dsu/verified.sha256
)
