#!/usr/bin/env bash
# Build without a VM or USB access. Reuse a single private work directory.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
a=$lab/artifacts
mkdir -p "$lab/logs"
python3 -B tests/test_storage.py -v
bash lab/ramkernel.sh ufs
bash lab/ramroot.sh ufs
bash lab/arm64.sh ufs
python3 -B tools/bootimg.py --kind ufs
bash lab/verify.sh ufs
cmp "$a/ufs/Image" "$a/ufs/Image.audited"
(
    cd "$a"
    shasum -a 256 xnu-ufs coral-ufs-root.img ufs/Image.audited ufs/coral-ufs.img > ufs/verified.sha256
    shasum -a 256 -c ufs/verified.sha256
)
